// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ai_reactions.h"

#include "ai_career.h"
#include "ai_career_spike.h"
#include "ai_drama.h"
#include "ai_field.h"
#include "ai_lines.h"
#include "ai_names.h"
#include "ai_paddock.h"
#include "ai_pressure.h"
#include "ai_racecraft.h"
#include "ai_steering.h"

#include "host_region.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <sstream>
#include <map>
#include <optional>
#include <mutex>
#include <set>
#include <string>
#include <utility>

#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DEFINE_BOOL(fm4_ai_reactions, true, "Forza Motorsport 4",
                    "AI reactions mod (Rev 1), on by default: AI drivers answer your rams and "
                    "passes with an emoji line at the left of the screen, remember you between "
                    "races, and drive differently; false turns it off");
REXCVAR_DEFINE_BOOL(fm4_ai_reactions_log, false, "Forza Motorsport 4",
                    "AI reactions: also log every car once a second (position, speed, race "
                    "position, lap progress)");
REXCVAR_DEFINE_BOOL(fm4_ai_reactions_overhead, true, "Forza Motorsport 4",
                    "AI reactions: also show each reply's emoji over the car that said it");
REXCVAR_DEFINE_BOOL(fm4_ai_reactions_field, true, "Forza Motorsport 4",
                    "AI reactions: show big moments between AI drivers near you (a hard hit, a "
                    "payback pass), at most one every 30 s");
REXCVAR_DEFINE_BOOL(fm4_ai_reactions_radio, true, "Forza Motorsport 4",
                    "AI reactions: now and then a rival or a friend talks on the radio (every "
                    "45-90 s, only when nothing else is showing)");
REXCVAR_DEFINE_BOOL(fm4_ai_reactions_behaviour, true, "Forza Motorsport 4",
                    "AI reactions: drivers also drive differently (moods after a reply, nerves "
                    "under pressure, lock-in bursts, defending, blue flags, the pack); on by "
                    "default with the mod");
REXCVAR_DEFINE_BOOL(fm4_ai_custom_names, true, "Forza Motorsport 4",
                    "AI drivers go by one-word names that tell their personality (Fury, Sprout, "
                    "Duke); off: the game's names. From the next race on");
REXCVAR_DEFINE_BOOL(fm4_ai_steering, true, "Forza Motorsport 4",
                    "AI reactions: with the driving changes on, a defending driver moves across "
                    "to block the car behind, and one backing down or being lapped moves to the "
                    "other side to let it by (PLAN-ai-drivers.md, E6)");
REXCVAR_DEFINE_DOUBLE(fm4_ai_steering_max, 4.5, "Forza Motorsport 4",
                      "AI reactions: how far across a blocking driver moves, in metres (the "
                      "bravest; rivals of the player half as far again)");
REXCVAR_DEFINE_STRING(fm4_ai_steering_test, "", "Forza Motorsport 4",
                      "AI reactions (testing): 'block' or 'aside' makes every AI driver with a car "
                      "close behind block it or move aside, whatever its mood");
REXCVAR_DEFINE_STRING(fm4_ai_reactions_behaviour_test, "", "Forza Motorsport 4",
                      "AI reactions (testing): 'sorry', 'room' or 'fired' puts every AI driver "
                      "in that mood 5 s after the player sets off");
REXCVAR_DEFINE_DOUBLE(fm4_ai_reactions_quiet_seconds, 8.0, "Forza Motorsport 4",
                      "AI reactions: for this long after a reply is shown, the next is less "
                      "likely to be (see fm4_ai_reactions_repeat_chance)");
REXCVAR_DEFINE_DOUBLE(fm4_ai_reactions_spacing, 2.5, "Forza Motorsport 4",
                      "AI reactions mod: seconds between the replies shown to the player, at "
                      "least, however many drivers are near; replies to the player's contact "
                      "and crashes are always shown");
REXCVAR_DEFINE_DOUBLE(fm4_ai_reactions_repeat_chance, 0.35, "Forza Motorsport 4",
                      "AI reactions: the chance a reply is shown with one shown in the last "
                      "fm4_ai_reactions_quiet_seconds; with two, this squared, and so on. The "
                      "replies that matter most (hard hits, dirty passes, a third strike) are "
                      "always shown. 1 shows every reply");
REXCVAR_DEFINE_DOUBLE(fm4_ai_skill_floor, 0.8, "Forza Motorsport 4",
                      "AI drivers (driving changes): no AI driver brakes or corners below this "
                      "share of its car's grip (the game rolls 0.69 to 0.99 in Quick Race)");
REXCVAR_DEFINE_DOUBLE(fm4_ai_skill_scale, 1.0, "Forza Motorsport 4",
                      "AI drivers (driving changes): every AI driver's braking and cornering skill "
                      "times this (0.8 to 1.3)");
REXCVAR_DEFINE_BOOL(fm4_ai_band_slow_field, true, "Forza Motorsport 4",
                    "AI drivers (driving changes): with the player outside the top 3 and 3 s or "
                    "more behind, the cars ahead ease off a little");
REXCVAR_DEFINE_DOUBLE(fm4_ai_torque_cap, 2.5, "Forza Motorsport 4",
                      "AI drivers (driving changes): the most the mod multiplies an AI car's "
                      "torque by (1 to 3)");
REXCVAR_DEFINE_DOUBLE(fm4_ai_band_start, 0.3, "Forza Motorsport 4",
                      "AI drivers (driving changes): seconds behind the player where the rubber "
                      "band's boost starts (0 to 5)");
REXCVAR_DEFINE_DOUBLE(fm4_ai_band_full, 4.0, "Forza Motorsport 4",
                      "AI drivers (driving changes): seconds behind the player where the rubber "
                      "band's boost is full (torque up to fm4_ai_torque_cap; 0.5 to 15)");
REXCVAR_DEFINE_DOUBLE(fm4_ai_band_pace, 1.08, "Forza Motorsport 4",
                      "AI drivers (driving changes): the rubber band's skill boost at full "
                      "strength (1 to 1.3)");
REXCVAR_DEFINE_DOUBLE(fm4_ai_band_slow_from, 3.0, "Forza Motorsport 4",
                      "AI drivers (driving changes): with fm4_ai_band_slow_field, seconds the "
                      "player is behind a car where it starts to ease off (0 to 20)");
REXCVAR_DEFINE_DOUBLE(fm4_ai_band_slow_full, 10.0, "Forza Motorsport 4",
                      "AI drivers (driving changes): and where it is at its slowest (1 to 30)");
REXCVAR_DEFINE_DOUBLE(fm4_ai_band_slow_pace, 0.85, "Forza Motorsport 4",
                      "AI drivers (driving changes): the slowest an eased-off car's skill goes, "
                      "as a share of its own (0.5 to 1)");
REXCVAR_DEFINE_DOUBLE(fm4_ai_mistake_chance, 0.45, "Forza Motorsport 4",
                      "AI drivers (driving changes): the chance of a braking mistake at a corner "
                      "for a fully stressed driver (0 to 1)");
REXCVAR_DEFINE_DOUBLE(fm4_ai_mistake_early_pace, 0.85, "Forza Motorsport 4",
                      "AI drivers (driving changes): a driver braking too early drops to this "
                      "share of its skill (0.5 to 1)");
REXCVAR_DEFINE_DOUBLE(fm4_ai_mistake_early_seconds, 0.8, "Forza Motorsport 4",
                      "AI drivers (driving changes): for this many seconds (0 to 3)");
REXCVAR_DEFINE_BOOL(fm4_ai_reactions_debug_view, false, "Forza Motorsport 4",
                    "AI reactions (testing): the debug view (]) is on from the start of a race");
REXCVAR_DEFINE_BOOL(fm4_ai_reactions_markers, false, "Forza Motorsport 4",
                    "AI reactions (testing): mark every AI car on screen with its race position");

namespace fm4_static_recomp::aireactions {
namespace {

// Rev 1 (SPIKE-ai-emotes.md, section 1).
constexpr uint32_t kAiCarVtable = 0x82003010;
constexpr uint32_t kAiCarDriverKind = 0x14;  // 0 for the human driver
constexpr uint32_t kAiCarCollision = 0x818;  // -> CCarDynamics + kDynCollision
constexpr uint32_t kAiCarLapFraction = 0x868;
constexpr uint32_t kDynVtable = 0x8200316C;
constexpr uint32_t kDynPosition = 0x10;
constexpr uint32_t kDynVelocity = 0x50;
constexpr uint32_t kDynCollision = 0x960;
// Phase 3 (SPIKE-ai-emotes.md, section 3 and the phase 3 tests).
constexpr uint32_t kMetaVtable = 0x821848DC;
constexpr uint32_t kMetaPassing = 0x48;
constexpr uint32_t kMetaConfig = 0x4C;
constexpr uint32_t kPassingVtable = 0x8218486C;
constexpr uint32_t kPassingCar = 0x1C;
constexpr uint32_t kPassingAggression = 0x2CC;
constexpr uint32_t kPassingClearance = 0x2D8;
// The line follower that steers the car (SPIKE-ai-emotes.md, R3 and R3b): CMetaAIDriver+0x3C is
// the CAIDrivatar, its +68 the follower, whose +788 points back at the CAICar and +288 holds the
// steering output (-1 to 1).
constexpr uint32_t kMetaDrivatar = 0x3C;
constexpr uint32_t kDrivatarFollower = 68;
constexpr uint32_t kFollowerCar = 788;
constexpr uint32_t kFollowerSteer = 288;
constexpr uint32_t kFollowerBrake = 296;
// The braking and cornering skill the braking planner reads (sub_82AA27E8: target speed from
// grip x cornering skill and brakes x braking skill); the game sets them through
// sub_82AA0608/0618 and re-rolls them whenever the driver changes driving state (sub_82A94F78).
constexpr uint32_t kFollowerCornering = 132;
constexpr uint32_t kFollowerBraking = 140;
constexpr uint32_t kMaxPerfDistance = 52;  // DistBehindForMaxPerf in the AISkills block
constexpr uint32_t kAggressionBlend = 0x82A91C08;  // re-blends the passing values
constexpr uint32_t kSkill = 280;                   // the AISkills block in the config
constexpr uint32_t kPaceFields[] = {36, 40, 44, 48};  // braking min/max, cornering min/max
// The meta driver's torque setter (SPIKE-ai-emotes.md, R1): sub_82A91A70(meta, f1 = factor)
// sets the car's torque to NominalTorqueScale x factor; meta+208 keeps the torque set last.
constexpr uint32_t kSetTorque = 0x82A91A70;
constexpr uint32_t kMetaTorque = 208;
constexpr uint32_t kNominalTorque = 68;  // NominalTorqueScale in the AISkills block

// The player has started driving above this speed (m/s): the order counts from then.
constexpr float kRaceStartSpeed = 3.0f;

// Drivers' names. Each driver (the player too) is a CPlayer, whose CCar points back to it and
// holds the car's position; the name is a string value (UTF-16 text at +4, its length + 1 at
// +8). Nothing found links a CPlayer to its CAICar, so they are matched by position.
constexpr uint32_t kPlayerVtable = 0x82006E34;
constexpr uint32_t kPlayerName = 0x80;
constexpr uint32_t kPlayerCar = 0x98;
constexpr uint32_t kCarPlayer = 0x2D8C;
constexpr uint32_t kCarPosition = 0x2DB0;
constexpr uint32_t kNameValueVtable = 0x8200267C;
constexpr float kNameMatchDistance = 0.5f;  // metres
constexpr uint64_t kNameSearchBytesPerTick = 2u << 20;  // as kSearchBytesPerTick

bool InGuest(uint32_t address, uint32_t size) {
  return address >= 0x10000 && address < 0xE0000000u - size;
}

uint32_t Word(const uint8_t* base, uint32_t address) {
  uint32_t value;
  std::memcpy(&value, base + address, 4);
  return std::byteswap(value);
}

float Float(const uint8_t* base, uint32_t address) { return std::bit_cast<float>(Word(base, address)); }

Vec3 LoadVec3(const uint8_t* base, uint32_t address) {
  return {Float(base, address), Float(base, address + 4), Float(base, address + 8)};
}

double WallSeconds() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

// Written by the hooks' threads.
std::mutex g_input_mutex;
std::set<uint32_t> g_ai_cars;               // CAICar objects seen constructed
std::map<uint32_t, double> g_stepped;       // CCarDynamics -> clock it was last stepped
std::vector<ContactSample> g_collisions;    // a and b are collision interfaces until Tick
std::map<uint32_t, int> g_collision_index;  // collision interface -> car index, for the hook
std::set<uint32_t> g_ai_drivers;            // CMetaAIDriver objects seen configured
double g_clock = 0;                         // seconds of main loop steps

// One AI driver's settings that the behaviour changes, as the game had them.
struct Driver {
  uint32_t meta = 0, passing = 0, config = 0;
  uint32_t follower = 0;  // 0: not found, no steering
  float pace[4] = {};   // the game's braking min/max, cornering min/max
  float max_perf = 0;   // metres behind the player from which the game gives it max skill
  float torque = 1;  // the car's torque as the game set it (meta+208)
  float held_braking = 0, held_cornering = 0;  // what the mod holds the follower at
  uint32_t skill_resets = 0, torque_resets = 0;  // times the game changed them back
  float live_torque = 1;  // the car's torque factor after the last hold
  float aggression = 0, clearance = 0;
  DriveSettings base;     // the driver's own: an improved rival's
  DriveSettings applied;  // what is in the game now, over the game's values
};

// The game thread's.
struct Race {
  bool active = false;
  bool racing = false;  // the player has set off
  bool finished = false;  // the player took the flag: nothing more until the next race
  bool recorded = false;  // the race is in the drivers' memory
  double set_off = 0;
  bool mood_test_done = false;
  double started = 0;
  double next_roster_check = 0;
  double next_log = 0;
  std::vector<uint32_t> ai_cars;   // CAICar, the player's first
  std::vector<uint32_t> dynamics;  // their CCarDynamics
  std::vector<CarState> cars;
  // The cars a frame earlier: a contact is judged by how they moved into it, before the
  // collision pushed them apart.
  std::vector<CarState> previous_cars;
  RaceOrder order;
  Director director;
  ContactMerger merger;
  Moods moods;
  std::vector<std::optional<Driver>> drivers;  // by car index
  std::vector<std::string> names;              // by car index, empty until found
  std::vector<bool> improved;                  // by car index: a rival the player beat last race
  std::vector<Personality> personalities;      // by car index, plain until named
  Proximity proximity;
  PlayerSkill skill;
  Fatigue fatigue;
  Nerves nerves;
  Racecraft craft;
  std::vector<DriveSettings> pack;             // by car: the pack's answer to the reputation
  Field field;
  Radio radio;
  // Phase E (PLAN-ai-drivers.md): stress and shaking it off, charging from far behind, the
  // rubber band, and this race's rivals.
  Stress stress;
  GapClock gaps;
  Charge charge;
  RaceRivals rivals;
  std::vector<DriveSettings> rival_settings;   // by car: a rival's boost and aggression
  RaceFriends friends;
  std::vector<float> contest;           // by car: points of racing with the player (RivalryOptions)
  std::vector<float> tone;              // by car: clean racing with the player (+) or dirty (-)
  std::vector<char> friend_lost;        // by car: a friend wronged too much this race
  std::vector<double> next_compliment;  // by car: a friend's next compliment
  std::vector<std::string> news;        // by car: what it has to say about earlier races
  std::string player_news;              // and anyone about the player's run
  double next_news = 0;
  int news_left = 0;
  std::vector<double> yield_until;      // by car: a friend's let-by decision holds until then
  std::vector<char> yielding;           // by car: a friend letting the player by now
  std::vector<double> kind_until;       // by car: after a kind word, nothing sour until then
  std::vector<double> rival_guard;      // by car: a rival keeps shutting the door until then
  std::mt19937 bond_rng{std::random_device{}()};
  Steering steering;
  Mistakes mistakes;
  CornerLearning learning;
  std::vector<float> heading, yaw;             // by car: travel direction, and its rate
  std::vector<uint32_t> colors;   // by car: its paint, 0xRRGGBB; 0: not known
  bool quick = false;     // a Quick Race: nothing remembered, a neutral start
  bool paused = false;    // the cars stopped stepping but are still there
  double paused_since = 0;
  std::vector<DriveSettings> band;             // by car: the rubber band's
  std::vector<std::optional<DriverPlan>> career;  // by car: the career season's, once named
  std::vector<double> gap;                     // by car: seconds behind the player (- ahead)
  double next_difficulty = 0;                  // the F3 difficulty table's next refresh
  std::mt19937 field_random{std::random_device{}()};
  uint64_t name_cursor = 0;                    // the name search, 0 once it is done
};
Race g_race;
constexpr RivalryOptions kRivalry;

// The debug view's sliders (the UI thread sets them, the game thread reads them).
std::mutex g_intensity_mutex;
Intensity g_intensity;

Intensity CurrentIntensity() {
  const std::lock_guard lock(g_intensity_mutex);
  return g_intensity;
}

}  // namespace

Intensity GetIntensity() { return CurrentIntensity(); }

void SetIntensity(const Intensity& intensity) {
  Intensity before;
  {
    const std::lock_guard lock(g_intensity_mutex);
    before = g_intensity;
    g_intensity = intensity;
  }
  for (const IntensitySlider& slider : kIntensitySliders) {
    if (before.*slider.field != intensity.*slider.field) {
      REXLOG_INFO("AI reactions: intensity {} x{:.2f} (was x{:.2f})", slider.label,
                  intensity.*slider.field, before.*slider.field);
    }
  }
}

namespace {

// A behaviour's settings at `k` times their strength (0: none).
DriveSettings Scaled(const DriveSettings& settings, float k) {
  if (k == 1.0f) {
    return settings;
  }
  if (k <= 0.0f) {
    return DriveSettings{};
  }
  return Magnify(settings, k);
}

// The lines (assets/ai-lines.txt, built in), none twice in a race. The game thread's.
LinePicker& Lines() {
  static LinePicker picker(BuiltInLines());
  return picker;
}

std::optional<SpokenLine> LineFor(std::string_view situation, const Personality& personality,
                                  bool rival, std::string_view name = {}, int count = 0) {
  const auto line = Lines().Pick(situation, SpeakerFor(personality, rival));
  if (!line) {
    return std::nullopt;
  }
  return SpokenLine{line->emoji, Fill(line->text, name, count)};
}

const Personality& PersonalityOfCar(int car) {
  static const Personality plain;
  return car > 0 && size_t(car) < g_race.personalities.size() ? g_race.personalities[size_t(car)]
                                                               : plain;
}

bool FriendOfPlayer(int car) { return car > 0 && g_race.friends.Is(car); }

// A friend moving over for the player now.
bool FriendYielding(size_t car) { return car < g_race.yielding.size() && g_race.yielding[car]; }

bool RivalOfPlayer(int car) {
  return car > 0 && !FriendOfPlayer(car) &&
         (g_race.rivals.Is(car) || g_race.director.Rival(size_t(car)));
}

// --- The camera (SPIKE-ai-emotes.md, phase 2) ---
// The game keeps several camera structs (the grid camera, the chase camera, ...), at addresses
// that change from run to run, and leaves old ones in memory unchanged. A search collects the
// ones near the player; the one in use is the one whose view keeps changing.
constexpr uint64_t kSearchStart = 0x40000000;  // where every camera has been seen
constexpr uint64_t kSearchFocusEnd = 0x50000000;
constexpr uint64_t kSearchEnd = 0xC0000000;
// About 0.4 ms a frame on the game thread while searching (16 MB cost 3-4 ms, a visible fps drop).
constexpr uint64_t kSearchBytesPerTick = 2u << 20;
constexpr size_t kMaxCandidates = 32;
constexpr size_t kMaxStale = 512;  // set-aside cameras watched for moving again
// The camera follows the player: one further away is some other view (a replay, a menu).
constexpr float kCameraMaxDistance = 80.0f;
// A camera whose view has not changed for this long while the player drives is a leftover.
constexpr double kCameraStaleSeconds = 0.4;
constexpr float kCameraStaleSpeed = 2.0f;  // m/s

struct CameraCandidate {
  std::array<float, 16> view{};
  bool changed = false;  // its view has changed since it was found
  double unchanged_since = 0;
};

struct CameraSearch {
  uint32_t address = 0;  // the camera in use
  std::optional<Camera> camera;
  std::map<uint32_t, CameraCandidate> candidates;
  // Cameras set aside this race (their view stood still while the player drove, or they stopped
  // reading as a camera near the player), with the view they had then. They are watched, not
  // searched for again: a camera the player switches back to, or one the pause stood still,
  // comes back as soon as its view moves.
  std::map<uint32_t, std::array<float, 16>> stale;
  bool searching = false;  // no camera in use: since search_started
  bool sweeping = false;   // a sweep of memory is under way
  uint64_t cursor = kSearchStart;
  bool wide = false;  // past the focus range
  uint64_t searched = 0;
  double search_started = 0;
  double search_ms = 0;  // time spent sweeping, for the log
};
CameraSearch g_camera;  // the game thread's
// The lap count of the race being set up or run (SetRaceLaps); 0: unknown, the race ends when
// the cars stop.
std::atomic<int> g_race_laps{0};

bool Committed(const uint8_t* base, uint64_t address, uint64_t size) {
  HostRegion info;
  if (!QueryHostRegion(base + address, info) || !info.readable) {
    return false;
  }
  const uint64_t end = info.end -
                       reinterpret_cast<uintptr_t>(base);
  return address + size <= end;
}

std::optional<Camera> ReadCamera(const uint8_t* base, uint32_t address, const Vec3& player) {
  std::array<float, 20> values;
  for (size_t i = 0; i < values.size(); ++i) {
    values[i] = Float(base, address + uint32_t(4 * i));
  }
  auto camera = ParseCamera(values);
  if (camera) {
    const Vec3 eye = CameraEye(*camera);
    const float dx = eye.x - player.x, dy = eye.y - player.y, dz = eye.z - player.z;
    if (dx * dx + dy * dy + dz * dz > kCameraMaxDistance * kCameraMaxDistance) {
      return std::nullopt;
    }
  }
  return camera;
}

// Searches the next slice of guest memory for cameras near the player. A sweep covers the
// focus range, and the rest of memory only if the focus range had none.
void SearchCameras(const uint8_t* base, const Vec3& player) {
  uint64_t budget = kSearchBytesPerTick;
  while (budget > 0 && g_camera.candidates.size() < kMaxCandidates) {
    const uint64_t limit = g_camera.wide ? kSearchEnd : kSearchFocusEnd;
    if (g_camera.cursor >= limit) {
      // A sweep is done. Its candidates are watched until one moves; with none, the next
      // sweep starts, wider if this one was not.
      g_camera.sweeping = g_camera.candidates.empty();
      g_camera.wide = g_camera.candidates.empty() && !g_camera.wide;
      g_camera.cursor = g_camera.wide ? 0x10000 : kSearchStart;
      return;
    }
    HostRegion info;
    if (!QueryHostRegion(base + g_camera.cursor, info)) {
      g_camera.cursor = limit;
      continue;
    }
    const uint64_t region_end = std::min<uint64_t>(
        info.end -
            reinterpret_cast<uintptr_t>(base),
        limit);
    const bool readable = info.readable;
    if (!readable) {
      g_camera.cursor = region_end;
      continue;
    }
    const uint64_t end = std::min(region_end, g_camera.cursor + budget);
    for (uint64_t at = (g_camera.cursor + 15) & ~uint64_t(15); at + 80 <= region_end && at < end;
         at += 16) {
      // The view matrix's last element is 1 and the field of view follows it.
      if (Word(base, uint32_t(at + 0x3C)) != 0x3F800000u ||
          g_camera.stale.contains(uint32_t(at)) || g_camera.candidates.contains(uint32_t(at))) {
        continue;
      }
      if (const auto camera = ReadCamera(base, uint32_t(at), player)) {
        g_camera.candidates[uint32_t(at)] = {camera->view, false, g_clock};
      }
    }
    budget -= end - g_camera.cursor;
    g_camera.searched += end - g_camera.cursor;
    g_camera.cursor = end;
  }
}

void UpdateCamera(const uint8_t* base, const Vec3& player, float player_speed) {
  // Every candidate: still a camera near the player, and still moving?
  for (auto it = g_camera.candidates.begin(); it != g_camera.candidates.end();) {
    const uint32_t address = it->first;
    CameraCandidate& candidate = it->second;
    const auto camera =
        Committed(base, address, 80) ? ReadCamera(base, address, player) : std::nullopt;
    if (!camera) {
      if (address == g_camera.address) {
        REXLOG_INFO("AI reactions: the camera at {:08X} went away", address);
      }
      if (g_camera.stale.size() < kMaxStale) {
        g_camera.stale[address] = {};
      }
      it = g_camera.candidates.erase(it);
      continue;
    }
    if (camera->view != candidate.view) {
      candidate.view = camera->view;
      candidate.changed = true;
      candidate.unchanged_since = g_clock;
    } else if (player_speed < kCameraStaleSpeed) {
      candidate.unchanged_since = g_clock;
    } else if (g_clock - candidate.unchanged_since > kCameraStaleSeconds) {
      if (address == g_camera.address) {
        REXLOG_INFO("AI reactions: the camera at {:08X} stopped following the player", address);
      }
      if (g_camera.stale.size() < kMaxStale) {
        g_camera.stale[address] = candidate.view;
      }
      it = g_camera.candidates.erase(it);
      continue;
    }
    ++it;
  }
  // A set-aside camera whose view moves again is back (the player switched back to it, or the
  // game ran again after a pause).
  for (auto it = g_camera.stale.begin(); it != g_camera.stale.end();) {
    const uint32_t address = it->first;
    const auto camera =
        Committed(base, address, 80) ? ReadCamera(base, address, player) : std::nullopt;
    if (camera && camera->view != it->second && g_camera.candidates.size() < kMaxCandidates) {
      REXLOG_INFO("AI reactions: the camera at {:08X} moves again", address);
      g_camera.candidates[address] = {camera->view, true, g_clock};
      it = g_camera.stale.erase(it);
      continue;
    }
    ++it;
  }
  // The one in use: the same one while it still moves (two moving cameras swapped every frame
  // after a race), else the candidate that moves nearest the player.
  uint32_t best = 0;
  float best_distance = 0;
  std::optional<Camera> best_camera;
  if (const auto current = g_camera.candidates.find(g_camera.address);
      current != g_camera.candidates.end() && current->second.changed) {
    best = current->first;
    best_camera = ReadCamera(base, best, player);
  }
  for (const auto& [address, candidate] : g_camera.candidates) {
    if (best) {
      break;
    }
    if (!candidate.changed) {
      continue;
    }
    const auto camera = ReadCamera(base, address, player);
    const Vec3 eye = CameraEye(*camera);
    const float distance = (eye.x - player.x) * (eye.x - player.x) +
                           (eye.y - player.y) * (eye.y - player.y) +
                           (eye.z - player.z) * (eye.z - player.z);
    if (!best || distance < best_distance) {
      best = address;
      best_distance = distance;
      best_camera = camera;
    }
  }
  if (best != g_camera.address && best) {
    REXLOG_INFO("AI reactions: camera at {:08X} ({} candidates; {} MB searched, {:.0f} ms, "
                "over {:.1f} s): field of view {:.1f}, aspect {:.3f}",
                best, g_camera.candidates.size(), g_camera.searched >> 20, g_camera.search_ms,
                g_clock - g_camera.search_started, best_camera->fov_y_degrees,
                best_camera->aspect);
  }
  g_camera.address = best;
  g_camera.camera = best_camera;
  // Keep searching until there is a camera in use.
  if (best) {
    g_camera.searching = false;
    return;
  }
  if (!g_camera.searching) {
    g_camera.searching = true;
    g_camera.searched = 0;
    g_camera.search_ms = 0;
    g_camera.search_started = g_clock;
  }
  if (g_camera.sweeping || g_camera.candidates.empty()) {
    g_camera.sweeping = true;
    const auto started = std::chrono::steady_clock::now();
    SearchCameras(base, player);
    g_camera.search_ms += std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - started)
                              .count();
  }
}

void ResetCamera() {
  g_camera.address = 0;
  g_camera.camera.reset();
  g_camera.candidates.clear();
  g_camera.stale.clear();
  g_camera.searching = false;
  g_camera.sweeping = false;
  g_camera.cursor = kSearchStart;
  g_camera.wide = false;
}

ShowGate g_gate;  // the game thread's
std::mutex g_feed_mutex;
Feed g_feed;
Bubbles g_bubbles;
std::vector<FloatingEmote> g_floating;
std::atomic<bool> g_debug{false};         // the "]" key; set on the UI thread
std::optional<DebugShown> g_debug_view;   // under g_feed_mutex
std::function<void(bool)> g_overlay_host;
bool g_overlay_shown = false;

void ShowOverlay(bool show) {
  std::function<void(bool)> host;
  {
    const std::lock_guard lock(g_feed_mutex);
    if (g_overlay_shown == show || !g_overlay_host) {
      return;
    }
    g_overlay_shown = show;
    host = g_overlay_host;
  }
  host(show);
}

// The race's cars: every constructed CAICar whose physics car steps, the human's first.
std::pair<std::vector<uint32_t>, std::vector<uint32_t>> FindCars(
    const uint8_t* base, const std::vector<uint32_t>& stepped) {
  std::vector<uint32_t> candidates;
  {
    const std::lock_guard lock(g_input_mutex);
    // Objects since freed or reused lose their vtable.
    std::erase_if(g_ai_cars, [&](uint32_t car) {
      return !InGuest(car, 0x900) || Word(base, car) != kAiCarVtable;
    });
    candidates.assign(g_ai_cars.begin(), g_ai_cars.end());
  }
  std::vector<std::pair<bool, uint32_t>> found;  // (AI, CAICar)
  for (const uint32_t car : candidates) {
    const uint32_t collision = Word(base, car + kAiCarCollision);
    if (collision < kDynCollision) {
      continue;
    }
    const uint32_t dynamics = collision - kDynCollision;
    if (!std::binary_search(stepped.begin(), stepped.end(), dynamics)) {
      continue;
    }
    found.emplace_back(Word(base, car + kAiCarDriverKind) != 0, car);
  }
  std::sort(found.begin(), found.end());
  std::vector<uint32_t> ai_cars, dynamics;
  // Exactly one human car, and someone to race.
  if (found.size() < 2 || found[0].first || found[1].first == false) {
    return {};
  }
  for (const auto& [ai, car] : found) {
    ai_cars.push_back(car);
    dynamics.push_back(Word(base, car + kAiCarCollision) - kDynCollision);
  }
  return {ai_cars, dynamics};
}

// --- Behaviour (phase 3) ---

void StoreFloat(uint8_t* base, uint32_t address, float value) {
  const uint32_t word = std::byteswap(std::bit_cast<uint32_t>(value));
  std::memcpy(base + address, &word, 4);
}

// The driver's objects are still the ones it had when linked.
bool DriverValid(const uint8_t* base, const Driver& driver) {
  return InGuest(driver.meta, 0x100) && Word(base, driver.meta) == kMetaVtable &&
         Word(base, driver.meta + kMetaPassing) == driver.passing &&
         Word(base, driver.meta + kMetaConfig) == driver.config &&
         InGuest(driver.passing, 0x400) && Word(base, driver.passing) == kPassingVtable &&
         InGuest(driver.config, 1676);
}

// Finds each AI car's driver among the configured CMetaAIDrivers and keeps its settings.
void LinkDrivers(const uint8_t* base) {
  std::vector<uint32_t> metas;
  {
    const std::lock_guard lock(g_input_mutex);
    std::erase_if(g_ai_drivers, [&](uint32_t meta) {
      return !InGuest(meta, 0x100) || Word(base, meta) != kMetaVtable;
    });
    metas.assign(g_ai_drivers.begin(), g_ai_drivers.end());
  }
  g_race.drivers.assign(g_race.ai_cars.size(), std::nullopt);
  size_t linked = 0;
  for (const uint32_t meta : metas) {
    Driver driver;
    driver.meta = meta;
    driver.passing = Word(base, meta + kMetaPassing);
    driver.config = Word(base, meta + kMetaConfig);
    if (!InGuest(driver.passing, 0x400) || Word(base, driver.passing) != kPassingVtable ||
        !InGuest(driver.config, 1676)) {
      continue;
    }
    const uint32_t car = Word(base, driver.passing + kPassingCar);
    const auto it = std::find(g_race.ai_cars.begin(), g_race.ai_cars.end(), car);
    if (it == g_race.ai_cars.end() || it == g_race.ai_cars.begin()) {
      continue;  // not in this race, or the player's
    }
    for (size_t i = 0; i < 4; ++i) {
      driver.pace[i] = Float(base, driver.config + kSkill + kPaceFields[i]);
    }
    driver.max_perf = Float(base, driver.config + kSkill + kMaxPerfDistance);
    driver.torque = Float(base, meta + kMetaTorque);
    driver.aggression = Float(base, driver.passing + kPassingAggression);
    driver.clearance = Float(base, driver.passing + kPassingClearance);
    const uint32_t drivatar = Word(base, meta + kMetaDrivatar);
    if (InGuest(drivatar, 0x100)) {
      const uint32_t follower = Word(base, drivatar + kDrivatarFollower);
      if (InGuest(follower, 0x400) && Word(base, follower + kFollowerCar) == car) {
        driver.follower = follower;
      }
    }
    const size_t index = size_t(it - g_race.ai_cars.begin());
    if (index < g_race.improved.size() && g_race.improved[index]) {
      driver.base = ImprovedRivalSettings();
    }
    g_race.drivers[index] = driver;
    ++linked;
  }
  size_t steered = 0;
  for (const auto& driver : g_race.drivers) {
    steered += driver && driver->follower ? 1 : 0;
  }
  REXLOG_INFO("AI reactions: behaviour: {} of {} AI drivers found ({} configured drivers seen), "
              "{} can steer",
              linked, g_race.ai_cars.size() - 1, metas.size(), steered);
}

void ApplySettings(uint8_t* base, const GuestCall& call, size_t car,
                   const DriveSettings& settings) {
  auto& slot = g_race.drivers[car];
  if (!slot || !DriverValid(base, *slot)) {
    return;
  }
  Driver& driver = *slot;
  // Pace and torque reach the car through HoldDrivers, every tick. The config keeps the game's
  // values (an older build scaled the skill there, which only landed at the game's next re-roll
  // and could linger after the mood had ended).
  const float aggression = settings.aggression.value_or(driver.aggression);
  const bool reblend = aggression != Float(base, driver.passing + kPassingAggression);
  StoreFloat(base, driver.passing + kPassingAggression, aggression);
  StoreFloat(base, driver.passing + kPassingClearance,
             settings.clearance.value_or(driver.clearance));
  if (reblend && call) {
    call(kAggressionBlend, driver.passing, 0.0);
  }
  driver.applied = settings;
}

float TorqueCap() { return float(std::clamp(REXCVAR_GET(fm4_ai_torque_cap), 1.0, 3.0)); }

}  // namespace

// The difficulty numbers from their cvars, clamped (also read by the F3 section).
BandOptions CurrentBand() {
  BandOptions o;
  o.start_gap = std::clamp(REXCVAR_GET(fm4_ai_band_start), 0.0, 5.0);
  o.full_gap = std::clamp(REXCVAR_GET(fm4_ai_band_full), 0.5, 15.0);
  o.max_torque = TorqueCap();
  o.max_pace = float(std::clamp(REXCVAR_GET(fm4_ai_band_pace), 1.0, 1.3));
  o.slow_field = REXCVAR_GET(fm4_ai_band_slow_field);
  o.slow_from = std::clamp(REXCVAR_GET(fm4_ai_band_slow_from), 0.0, 20.0);
  o.slow_full = std::clamp(REXCVAR_GET(fm4_ai_band_slow_full), 1.0, 30.0);
  o.slow_pace = float(std::clamp(REXCVAR_GET(fm4_ai_band_slow_pace), 0.5, 1.0));
  return o;
}

MistakeOptions CurrentMistakes() {
  MistakeOptions o;
  o.chance = float(std::clamp(REXCVAR_GET(fm4_ai_mistake_chance), 0.0, 1.0));
  o.early_pace = float(std::clamp(REXCVAR_GET(fm4_ai_mistake_early_pace), 0.5, 1.0));
  o.early_seconds = std::clamp(REXCVAR_GET(fm4_ai_mistake_early_seconds), 0.0, 3.0);
  return o;
}

namespace {

// Torque through the game's setter, which writes it into the car; skipped when it is already so.
// Returns whether it had to be set.
bool SetTorque(uint8_t* base, const GuestCall& call, const Driver& driver, float factor) {
  const float nominal = Float(base, driver.config + kSkill + kNominalTorque);
  const float torque = driver.torque * factor;
  if (!call || nominal <= 0.01f || std::fabs(torque - Float(base, driver.meta + kMetaTorque)) <= 1e-4f) {
    return false;
  }
  call(kSetTorque, driver.meta, double(torque / nominal));
  return true;
}

// Whether the car is behind the player by more than its DistBehindForMaxPerf metres (where the
// game itself gives a driver its max skill).
bool FarBehindPlayer(size_t car, float metres) {
  if (car >= g_race.cars.size() || g_race.order.Position(car) < g_race.order.Position(0)) {
    return false;
  }
  const float dx = g_race.cars[car].position.x - g_race.cars[0].position.x;
  const float dz = g_race.cars[car].position.z - g_race.cars[0].position.z;
  return std::sqrt(dx * dx + dz * dz) > metres;
}

// Every tick: puts each driver's braking and cornering skill and torque back to what the mod
// wants. The game re-rolls the skill and resets the torque whenever a driver starts following or
// passing someone (sub_82A94F78), which used to wipe a boost just when the driver was catching up.
void HoldDrivers(uint8_t* base, const GuestCall& call) {
  const float floor = float(std::clamp(REXCVAR_GET(fm4_ai_skill_floor), 0.0, 1.2));
  const float scale = float(std::clamp(REXCVAR_GET(fm4_ai_skill_scale), 0.8, 1.3));
  const float cap = TorqueCap();
  for (size_t car = 1; car < g_race.drivers.size(); ++car) {
    auto& slot = g_race.drivers[car];
    if (!slot || !DriverValid(base, *slot)) {
      continue;
    }
    Driver& driver = *slot;
    if (driver.follower && InGuest(driver.follower, 0x400)) {
      const bool far_back = FarBehindPlayer(car, driver.max_perf);
      const float pace = driver.applied.pace;
      driver.held_braking = HeldSkill(driver.pace[0], driver.pace[1], far_back, floor, scale, pace);
      driver.held_cornering = HeldSkill(driver.pace[2], driver.pace[3], far_back, floor, scale, pace);
      const float braking = Float(base, driver.follower + kFollowerBraking);
      const float cornering = Float(base, driver.follower + kFollowerCornering);
      if (std::fabs(braking - driver.held_braking) > 1e-4f ||
          std::fabs(cornering - driver.held_cornering) > 1e-4f) {
        StoreFloat(base, driver.follower + kFollowerBraking, driver.held_braking);
        StoreFloat(base, driver.follower + kFollowerCornering, driver.held_cornering);
        ++driver.skill_resets;
      }
    }
    // The game sets the torque itself almost every tick (about 250 times a second across the
    // field in the hold test), so a boost has to be put back each tick. At no boost the game's
    // own value (x1, its catch-up being off in Quick Race) is left alone, which saves the call.
    const float wanted = std::min(cap, driver.applied.torque);
    const bool boosted = std::fabs(wanted - 1.0f) > 1e-3f ||
                         std::fabs(Float(base, driver.meta + kMetaTorque) - driver.torque) >
                             0.02f * driver.torque;
    if (boosted && SetTorque(base, call, driver, wanted)) {
      ++driver.torque_resets;
    }
    if (driver.torque > 0.01f) {
      driver.live_torque = Float(base, driver.meta + kMetaTorque) / driver.torque;
    }
  }
}

bool NearPlayer(int car, float metres);

// The driver's racecraft now, as it applies to the player: a friend never defends against them,
// a rival always does while they are close behind, and for longer after.
Craft CraftOf(size_t car) {
  Craft craft = g_race.craft.Current(car, g_clock);
  if (car >= g_race.rival_guard.size()) {
    return craft;
  }
  const bool behind = g_race.order.Position(car) < g_race.order.Position(0);  // the player is
  if (FriendOfPlayer(int(car))) {
    return craft == Craft::kDefend && behind && NearPlayer(int(car), 60.0f) ? Craft::kNone : craft;
  }
  if (!g_race.rivals.Is(int(car)) || craft == Craft::kYield || craft == Craft::kHoldLine) {
    return craft;
  }
  if (behind && NearPlayer(int(car), 30.0f)) {
    g_race.rival_guard[car] = g_clock + 10.0;
  }
  return behind && g_clock < g_race.rival_guard[car] ? Craft::kDefend : craft;
}

void UpdateMoods(uint8_t* base, const GuestCall& call) {
  const Intensity k = CurrentIntensity();
  for (size_t car = 1; car < g_race.drivers.size(); ++car) {
    if (!g_race.drivers[car]) {
      continue;
    }
    const Mood mood = g_race.moods.Get(car, g_clock);
    const Nerve nerve = g_race.nerves.Current(car, g_clock);
    const bool sloppy = g_race.fatigue.Sloppy(car, g_clock);
    const Craft craft = CraftOf(car);
    const DriveSettings pack =
        Scaled(car < g_race.pack.size() ? g_race.pack[car] : DriveSettings{}, k.pack);
    DriveSettings own = Combine(g_race.drivers[car]->base, pack);
    // Corners learned from the player: a little more pace.
    // All artificial boosts (learning, the rubber band, shaking off stress, charging, a rival's
    // threat) scale with one debug multiplier on top of their own.
    const float boost = std::max(0.0f, k.boosts);
    const float learned = g_race.learning.Gain(car) * boost;
    own.pace *= 1.0f + learned;
    if (sloppy) {
      own = Combine(own, SloppySettings());
    }
    const DriveSettings band =
        Scaled(car < g_race.band.size() ? g_race.band[car] : DriveSettings{}, k.band * boost);
    own = Combine(own, band);
    const bool shook = g_race.stress.Boosted(car, g_clock);
    if (shook) {
      own = Combine(own, Scaled(ShakeItOffSettings(), boost));
    }
    const bool rival = g_race.rivals.Is(int(car));
    const bool charging = g_race.charge.Active(car, g_clock);
    if (charging) {
      own = Combine(own, Scaled(ChargeSettings(rival), k.charge * boost));
    }
    const DriveSettings threat =
        rival && car < g_race.rival_settings.size()
            ? Scaled(g_race.rival_settings[car], k.rivals * boost)
            : DriveSettings{};
    own = Combine(own, threat);
    // Later ones win: defending gives way to nerves, nerves to a blue flag, all to the mood.
    DriveSettings settings = own;
    const int chased = g_race.proximity.Chasing(car);
    const bool after = chased > 0 && g_race.field.Grudge(car, size_t(chased), g_clock) >= 2.0f;
    if (after) {
      DriveSettings hunt;
      hunt.aggression = 1.0f;
      settings = Combine(settings, hunt);
    }
    if (craft == Craft::kDefend) {
      settings = Combine(settings, SettingsFor(craft));
    }
    // A rival does not back down from the player while shutting the door.
    DriveSettings nerves =
        craft == Craft::kDefend && nerve == Nerve::kBackDown && g_race.rivals.Is(int(car))
            ? DriveSettings{}
            : Scaled(SettingsFor(nerve), k.nerves);
    if (nerves.pace < 1.0f && g_race.proximity.PressedBy(car) != 0) {
      nerves.pace = 1.0f;  // only the player's pressure costs a driver pace, not another AI's
    }
    settings = Combine(settings, nerves);
    if (craft != Craft::kDefend) {
      settings = Combine(settings, SettingsFor(craft));
    }
    settings = Combine(settings, Scaled(SettingsFor(mood), k.moods));
    if (rival) {
      // A rival of the player's: every change stronger.
      settings = Magnify(settings, 1.0f + 0.5f * k.rivals);
    }
    // The career season's part, after the rival's multiplier so its caps hold.
    const DriverPlan* const career =
        car < g_race.career.size() && g_race.career[car] ? &*g_race.career[car] : nullptr;
    if (career) {
      settings.pace *= career->skill;
      settings.torque *= career->torque;
      if (career->aggression > 0) {
        const float now = settings.aggression.value_or(g_race.drivers[car]->aggression);
        settings.aggression = std::max(now, std::min(1.0f, now + career->aggression));
      }
      if (career->room > 0) {
        const float now = settings.clearance.value_or(g_race.drivers[car]->clearance);
        settings.clearance = std::min(now, std::max(0.2f, now - career->room));
      }
    }
    // A friend moving over for the player.
    const bool yielding = FriendYielding(car);
    if (yielding) {
      settings = Combine(settings, FriendYieldSettings());
    }
    // A braking point taken too early: a moment of lower pace.
    const bool early = g_race.mistakes.Early(car, g_clock);
    if (early) {
      settings = Combine(settings, g_race.mistakes.EarlySettings());
    }
    if (settings == g_race.drivers[car]->applied) {
      continue;
    }
    REXLOG_INFO("AI reactions: t={:.2f} P{} (#{}) {}, {}{}{}{}{}{}{}{}{}{}{}{}{}{}{}: pace x{:.2f}, "
                "aggression {}, clearance {}, torque x{:.2f}",
                g_clock - g_race.started, g_race.order.Position(car), car, MoodName(mood),
                NerveName(nerve),
                yielding ? ", a friend letting the player by" : "",
                early ? ", braked too early" : "",
                learned > 0 ? std::format(", learned +{:.1f}%", learned * 100) : std::string(),
                threat == DriveSettings{}
                    ? std::string()
                    : std::format(", rival threat torque {:.2f}{}", threat.torque,
                                  threat.aggression ? " hunting the player" : ""),
                sloppy ? ", sloppy" : "",
                band == DriveSettings{} ? std::string()
                                        : std::format(", band pace {:.2f} torque {:.2f}",
                                                      band.pace, band.torque),
                shook ? ", shook it off" : "", charging ? ", charging" : "",
                rival ? ", race rival x1.5" : "",
                craft != Craft::kNone ? std::format(", {}", CraftName(craft)) : std::string(),
                pack == DriveSettings{} ? "" : ", pack",
                after ? std::format(", after #{}", chased) : std::string(),
                g_race.drivers[car]->base == DriveSettings{} ? "" : " (improved rival)",
                career ? std::format(", season skill x{:.3f} torque x{:.2f} grudge {}",
                                     career->skill, career->torque, career->heat)
                       : std::string(),
                settings.pace,
                settings.aggression ? std::format("{:.2f}", *settings.aggression) : "game's",
                settings.clearance ? std::format("{:.1f} m", *settings.clearance) : "game's",
                settings.torque);
    ApplySettings(base, call, car, settings);
    const Driver& driver = *g_race.drivers[car];
    REXLOG_INFO("AI reactions:   #{} now: braking {:.3f} cornering {:.3f} (held from the next "
                "tick), aggression {:.2f}, clearance {:.2f}, torque {:.3f} (was {:.3f}){}",
                car, driver.held_braking, driver.held_cornering,
                Float(base, driver.passing + kPassingAggression),
                Float(base, driver.passing + kPassingClearance),
                Float(base, driver.meta + kMetaTorque), driver.torque,
                driver.applied == settings ? "" : " (not applied: the driver went away)");
  }
}

// Puts every changed driver back as the game had it.
// E6 steering: what the hook on each follower's steering adds to its target point (SteerTarget),
// set once a tick. Read on the AI update, which may run on another thread.
struct TargetShift {
  float x = 0, z = 0;  // metres to add
};
std::mutex g_shift_mutex;
std::map<uint32_t, TargetShift> g_shifts;  // by follower
uint64_t g_shifts_applied = 0;

void ClearShifts() {
  const std::lock_guard lock(g_shift_mutex);
  g_shifts.clear();
}

void RestoreDrivers(uint8_t* base, const GuestCall& call) {
  ClearShifts();
  size_t restored = 0;
  for (size_t car = 1; car < g_race.drivers.size(); ++car) {
    auto& slot = g_race.drivers[car];
    if (!slot) {
      continue;
    }
    if (slot->skill_resets || slot->torque_resets) {
      REXLOG_INFO("AI reactions: #{} held: the game changed its skill {} times and its torque {} "
                  "times this race", car, slot->skill_resets, slot->torque_resets);
    }
    if (slot->applied != DriveSettings{}) {
      ApplySettings(base, call, car, DriveSettings{});
      if (DriverValid(base, *slot)) {
        SetTorque(base, call, *slot, 1.0f);
      }
      ++restored;
    }
  }
  if (restored) {
    REXLOG_INFO("AI reactions: behaviour: {} drivers back to normal", restored);
  }
  g_race.drivers.clear();
}

// --- What drivers remember between races, and the player's reputation ---

std::filesystem::path g_memory_path;  // set at start-up
bool g_memory_loaded = false;
Paddock g_paddock;
std::mutex g_past_mutex;  // the first load, and g_past
Paddock g_past;           // g_paddock as of the load or the last race recorded
Reputation g_reputation;
ReputationMeter g_meter;  // under g_feed_mutex
double g_reputation_saved_at = 0;  // g_clock
bool g_reputation_unsaved = false;

void LoadMemory() {
  const std::lock_guard lock(g_past_mutex);
  if (g_memory_loaded) {
    return;
  }
  g_memory_loaded = true;
  if (g_memory_path.empty()) {
    REXLOG_INFO("AI reactions: no memory file; drivers forget between races");
    return;
  }
  std::ifstream file(g_memory_path, std::ios::binary);
  if (!file) {
    REXLOG_INFO("AI reactions: no driver memory yet ({})", g_memory_path.string());
    return;
  }
  std::stringstream text;
  text << file.rdbuf();
  g_paddock = Paddock::Parse(text.str());
  g_past = g_paddock;
  g_reputation.set_score(g_paddock.reputation);
  size_t rivals = 0;
  for (const auto& [name, record] : g_paddock.drivers) {
    rivals += g_paddock.Rival(record) ? 1 : 0;
  }
  REXLOG_INFO("AI reactions: driver memory loaded from {}: {} races, {} drivers, {} rivals, "
              "reputation {:.1f} ({})",
              g_memory_path.string(), g_paddock.races, g_paddock.drivers.size(), rivals,
              g_reputation.score(), Reputation::Label(g_reputation.score()));
}

void SaveMemory() {
  if (g_memory_path.empty()) {
    return;
  }
  g_paddock.reputation = g_reputation.score();
  const std::filesystem::path temp = g_memory_path.string() + ".tmp";
  {
    std::ofstream file(temp, std::ios::binary | std::ios::trunc);
    file << g_paddock.Serialize();
    if (!file) {
      REXLOG_ERROR("AI reactions: cannot write {}", temp.string());
      return;
    }
  }
  std::error_code error;
  std::filesystem::rename(temp, g_memory_path, error);
  if (error) {
    REXLOG_ERROR("AI reactions: cannot replace {}: {}", g_memory_path.string(), error.message());
    return;
  }
  REXLOG_INFO("AI reactions: driver memory saved ({} races, {} drivers, reputation {:.1f})",
              g_paddock.races, g_paddock.drivers.size(), g_paddock.reputation);
}

// A named driver's memory of the player, into this race.
void RememberDriver(size_t car, const std::string& name) {
  if (g_race.quick) {
    return;  // a Quick Race starts neutral: no one remembers anything
  }
  LoadMemory();
  const DriverRecord* record = g_paddock.Find(std::string(OriginalName(name)));
  if (!record) {
    return;
  }
  const bool rival = g_paddock.Rival(*record);
  g_race.director.Remember(car, g_clock, record->grudge, record->respect, record->rivalry, rival,
                           record->beaten_last);
  if (car < g_race.improved.size()) {
    g_race.improved[car] = rival && record->beaten_last;
  }
  if (rival && g_race.rivals.Add(int(car))) {
    g_race.director.SetRaceRival(car, true);
    REXLOG_INFO("AI reactions: #{} {} is one of this race's rivals (from earlier races)", car,
                name);
  }
  if (g_paddock.Friend(*record) && g_race.friends.Add(int(car))) {
    if (car < g_race.next_compliment.size()) {
      g_race.next_compliment[car] = g_clock + 25.0;
    }
    REXLOG_INFO("AI friends: #{} {} is one of this race's friends (from earlier races, "
                "friendship {:.1f})",
                car, name, record->friendship);
  }
  REXLOG_INFO("AI reactions: #{} {} remembers the player: grudge {:.1f}, respect {:.1f}, "
              "rivalry {:.1f}{}{}, {} races (player ahead in {})",
              car, name, record->grudge, record->respect, record->rivalry,
              rival ? " (a rival)" : "", rival && record->beaten_last ? ", back sharper" : "",
              record->races, record->player_ahead);
}

// The briefing's word on a driver, into this race; a Quick Race's rivals and friend are its own.
// Once the player is away: until then the picks can change.
void TakePlan(size_t car) {
  if (car >= g_race.career.size() || car >= g_race.names.size() || g_race.names[car].empty()) {
    return;
  }
  g_race.career[car] = aicareer::PlanFor(OriginalName(g_race.names[car]));
  if (!g_race.racing || !g_race.quick || !g_race.career[car]) {
    return;
  }
  const DriverPlan& plan = *g_race.career[car];
  if (plan.rival && g_race.rivals.Add(int(car))) {
    g_race.director.SetRaceRival(car, true);
    REXLOG_INFO("AI rivals: #{} {} is a rival from the Quick Race briefing", car, plan.label);
  } else if (plan.friendly && g_race.friends.Add(int(car))) {
    g_race.next_compliment[car] = g_clock + 25.0;
    REXLOG_INFO("AI friends: #{} {} is the player's friend from the Quick Race briefing", car,
                plan.label);
  }
}

// What the drivers can bring up about earlier races (a career race only).
void TakeNews() {
  g_race.next_news = g_clock + 12.0;
  g_race.news_left = 5;
  if (g_race.quick) {
    return;
  }
  std::string list;
  for (size_t i = 1; i < g_race.news.size() && i < g_race.names.size(); ++i) {
    if (!g_race.names[i].empty() && g_race.career[i]) {
      g_race.news[i] = aicareer::NewsFor(OriginalName(g_race.names[i]));
      if (!g_race.news[i].empty()) {
        list += std::format(" #{} {} ({})", i, g_race.names[i], g_race.news[i]);
      }
    }
  }
  g_race.player_news = aicareer::NewsFor("");
  REXLOG_INFO("AI news: from earlier races:{}{}", list.empty() ? " nothing" : list,
              g_race.player_news.empty() ? "" : "; the player is " + g_race.player_news);
}

// The player's conduct into their reputation.
void UpdateReputation() {
  for (const ConductEvent& event : g_race.director.TakeConduct()) {
    const float change = g_reputation.Apply(event.conduct, event.closing);
    REXLOG_INFO("AI reactions: t={:.2f} reputation {:+.0f} to {:.1f} ({}) for #{}",
                event.time - g_race.started, change, g_reputation.score(),
                Reputation::Label(g_reputation.score()), event.car);
    if (change != 0.0f) {
      g_reputation_unsaved = true;
      const std::lock_guard lock(g_feed_mutex);
      g_meter.ShowChange(WallSeconds(), g_reputation.score(), change);
    }
  }
  // Kept during the race too, in case the game is closed before it ends (not in a Quick Race).
  if (g_reputation_unsaved && !g_race.quick && g_clock - g_reputation_saved_at >= 10.0) {
    g_reputation_unsaved = false;
    g_reputation_saved_at = g_clock;
    SaveMemory();
  }
}

// Rivalries and friendships that began or ended with the race: the notice after it.
void TellBonds(const std::vector<Bond>& bonds) {
  std::vector<aicareer::BondNotice> notices;
  for (const Bond& bond : bonds) {
    aicareer::BondNotice notice{bond, {}};
    const Personality personality = PersonalityFor(bond.name);
    if (bond.kind == BondKind::kNewFriend || bond.kind == BondKind::kNewRival) {
      const std::string replaced = aicareer::Label(bond.replaced);
      const bool made_friend = bond.kind == BondKind::kNewFriend;
      if (const auto line = LineFor(made_friend              ? "friend.new"
                                    : bond.replaced.empty() ? "rival.new"
                                                            : "rival.takeover",
                                    personality, !made_friend, replaced)) {
        notice.line = *line;
      }
    }
    notices.push_back(std::move(notice));
  }
  aicareer::TellBonds(std::move(notices), WallSeconds());
}

// At the end of a race the player drove in: what each driver takes into the next. Only a race to
// the flag (`finished`) makes or ends rivalries and friendships.
void RecordRace(bool finished) {
  if (!g_race.racing || g_race.recorded) {
    return;
  }
  g_race.recorded = true;
  UpdateReputation();
  if (g_race.quick) {
    // Nothing from a Quick Race is kept: the career's reputation comes back.
    g_reputation_unsaved = false;
    g_reputation.set_score(g_paddock.reputation);
    REXLOG_INFO("AI reactions: a Quick Race: nothing remembered (reputation back to {:.1f})",
                g_reputation.score());
    return;
  }
  constexpr double kMinimumSeconds = 60.0;
  const double driven = g_clock - g_race.set_off;
  if (driven >= kMinimumSeconds) {
    std::vector<Paddock::Result> results;
    for (size_t i = 1; i < g_race.names.size() && i < g_race.cars.size(); ++i) {
      if (g_race.names[i].empty()) {
        continue;
      }
      const float wrongs = float(g_race.director.Wrongs(i));
      const DriverRecord* record = g_paddock.Find(std::string(OriginalName(g_race.names[i])));
      const float tone = g_race.tone[i] - wrongs;
      const float chance = std::clamp(
          FriendChance(g_race.personalities[i], (record ? record->tone : 0.0f) + tone,
                       g_reputation.score()) *
              std::max(0.0f, CurrentIntensity().friends),
          0.0f, 0.95f);
      results.push_back({std::string(OriginalName(g_race.names[i])), g_race.director.GrudgeValue(i, g_clock),
                         g_race.director.Respect(i),
                         g_race.order.Position(0) < g_race.order.Position(i),
                         g_race.contest[i] + wrongs, tone, chance, g_race.friend_lost[i] != 0});
    }
    TellBonds(g_paddock.Record(results, finished, g_race.bond_rng));
    {
      const std::lock_guard lock(g_past_mutex);
      g_past = g_paddock;
    }
    REXLOG_INFO("AI reactions: race recorded for {} drivers after {:.0f} s (player P{}{}); {} rivals "
                "and {} friends, {} races since the last new one (due after {})",
                results.size(), driven, g_race.order.Position(0),
                finished ? "" : ", not finished", g_paddock.Rivals(), g_paddock.Friends(),
                g_paddock.bond_wait, g_paddock.bond_due);
  } else {
    REXLOG_INFO("AI reactions: race too short to remember ({:.0f} s); reputation kept",
                driven);
  }
  g_reputation_unsaved = false;
  SaveMemory();
}

// A CPlayer's name as the game has it, empty if it has none.
std::u16string RawPlayerName(const uint8_t* base, uint32_t at) {
  const uint32_t value = Word(base, at + kPlayerName);
  if (!InGuest(value, 12) || !Committed(base, value, 12) ||
      Word(base, value) != kNameValueVtable) {
    return {};
  }
  const uint32_t text = Word(base, value + 4);
  const uint32_t length = Word(base, value + 8);
  if (length < 2 || length > 64 || !InGuest(text, length * 2) ||
      !Committed(base, text, length * 2)) {
    return {};
  }
  std::u16string raw;
  for (uint32_t i = 0; i + 1 < length; ++i) {
    raw += char16_t(base[text + 2 * i] << 8 | base[text + 2 * i + 1]);
  }
  return raw;
}

// One CPlayer's name and the car it drives, if `at` is one.
void ReadPlayer(const uint8_t* base, uint32_t at) {
  const uint32_t car = Word(base, at + kPlayerCar);
  if (!InGuest(car, kCarPosition + 12) || !Committed(base, car, kCarPosition + 12) ||
      Word(base, car + kCarPlayer) != at) {
    return;
  }
  const std::u16string raw = RawPlayerName(base, at);
  if (raw.empty()) {
    return;
  }
  const Vec3 position = LoadVec3(base, car + kCarPosition);
  for (size_t i = 0; i < g_race.cars.size(); ++i) {
    const Vec3& p = g_race.cars[i].position;
    const float dx = p.x - position.x, dy = p.y - position.y, dz = p.z - position.z;
    if (dx * dx + dy * dy + dz * dz < kNameMatchDistance * kNameMatchDistance) {
      const std::string name = DriverName(raw);
      if (!name.empty() && g_race.names[i].empty()) {
        g_race.names[i] = name;
        const Personality personality = PersonalityFor(OriginalName(name));
        if (i > 0) {
          g_race.director.SetPersonality(i, personality);
          g_race.moods.SetPersonality(i, personality);
          if (i < g_race.personalities.size()) {
            g_race.personalities[i] = personality;
          }
          RememberDriver(i, name);
          TakePlan(i);
        }
        REXLOG_INFO("AI reactions: car #{} is driven by \"{}\" (CPlayer {:08X}){}", i, name, at,
                    i > 0 ? std::format(", a {} (confidence {:.2f})",
                                        TemperamentName(personality.temperament),
                                        personality.confidence)
                          : std::string());
      }
      return;
    }
  }
}

// Searches guest memory for the drivers a slice at a time, once per race.
void SearchNames(const uint8_t* base) {
  if (g_race.name_cursor == 0) {
    return;
  }
  uint64_t budget = kNameSearchBytesPerTick;
  while (budget > 0 && g_race.name_cursor < kSearchEnd) {
    HostRegion info;
    if (!QueryHostRegion(base + g_race.name_cursor, info)) {
      g_race.name_cursor = kSearchEnd;
      break;
    }
    const uint64_t region_end = std::min<uint64_t>(
        info.end -
            reinterpret_cast<uintptr_t>(base),
        kSearchEnd);
    const bool readable = info.readable;
    if (!readable) {
      g_race.name_cursor = region_end;
      continue;
    }
    const uint64_t end = std::min(region_end, g_race.name_cursor + budget);
    for (uint64_t at = (g_race.name_cursor + 3) & ~uint64_t(3);
         at + kPlayerCar + 4 <= region_end && at < end; at += 4) {
      if (Word(base, uint32_t(at)) == kPlayerVtable) {
        ReadPlayer(base, uint32_t(at));
      }
    }
    budget -= end - g_race.name_cursor;
    g_race.name_cursor = end;
  }
  const size_t named = size_t(std::count_if(g_race.names.begin() + 1, g_race.names.end(),
                                            [](const std::string& name) { return !name.empty(); }));
  if (g_race.name_cursor >= kSearchEnd || named + 1 == g_race.names.size()) {
    REXLOG_INFO("AI reactions: names found for {} of {} AI cars", named, g_race.names.size() - 1);
    g_race.name_cursor = 0;
  }
}

// A Quick Race's cars on the grid, named: its briefing can be made.
void BriefQuickRace() {
  // Cars behind the line are at the end of the lap before the first.
  const auto progress = [](const CarState& car) {
    return car.lap_fraction > 0.5f ? car.lap_fraction - 1.0f : car.lap_fraction;
  };
  std::vector<std::pair<std::string, int>> grid;
  for (size_t i = 0; i < g_race.cars.size(); ++i) {
    if (i > 0 && g_race.names[i].empty()) {
      continue;
    }
    const auto ahead = std::ranges::count_if(g_race.cars, [&](const CarState& other) {
      return progress(other) > progress(g_race.cars[i]);
    });
    grid.emplace_back(i == 0 ? std::string() : std::string(OriginalName(g_race.names[i])),
                      int(ahead) + 1);
  }
  aicareer::QuickField(grid);
}

void StartRace(std::vector<uint32_t> ai_cars, std::vector<uint32_t> dynamics) {
  g_race.ai_cars = std::move(ai_cars);
  g_race.dynamics = std::move(dynamics);
  g_race.cars.assign(g_race.ai_cars.size(), CarState{});
  g_race.previous_cars.clear();
  g_race.racing = false;
  g_race.order.Reset(g_race.ai_cars.size());
  g_race.director.Reset(g_race.ai_cars.size());
  g_race.merger.Clear();
  g_race.moods.Reset(g_race.ai_cars.size());
  g_race.personalities.assign(g_race.ai_cars.size(), Personality{});
  g_race.proximity.Reset(g_race.ai_cars.size());
  g_race.skill.Reset();
  g_race.fatigue.Reset(g_race.ai_cars.size());
  g_race.nerves.Reset(g_race.ai_cars.size());
  g_race.craft.Reset(g_race.ai_cars.size());
  g_race.field.Reset(g_race.ai_cars.size());
  g_race.stress.Reset(g_race.ai_cars.size());
  g_race.gaps.Reset();
  g_race.charge.Reset(g_race.ai_cars.size());
  g_race.rival_settings.assign(g_race.ai_cars.size(), DriveSettings{});
  g_race.friends.Reset();
  g_race.tone.assign(g_race.ai_cars.size(), 0.0f);
  g_race.friend_lost.assign(g_race.ai_cars.size(), 0);
  g_race.contest.assign(g_race.ai_cars.size(), 0.0f);
  g_race.next_compliment.assign(g_race.ai_cars.size(), 0.0);
  g_race.news.assign(g_race.ai_cars.size(), {});
  g_race.player_news.clear();
  g_race.yield_until.assign(g_race.ai_cars.size(), 0.0);
  g_race.yielding.assign(g_race.ai_cars.size(), 0);
  g_race.kind_until.assign(g_race.ai_cars.size(), 0.0);
  g_race.rival_guard.assign(g_race.ai_cars.size(), 0.0);
  g_race.mistakes.Reset(g_race.ai_cars.size());
  g_race.heading.assign(g_race.ai_cars.size(), 0.0f);
  g_race.yaw.assign(g_race.ai_cars.size(), 0.0f);
  g_race.paused = false;
  g_race.colors.assign(g_race.ai_cars.size(), 0);
  g_race.band.assign(g_race.ai_cars.size(), DriveSettings{});
  g_race.career.assign(g_race.ai_cars.size(), std::nullopt);
  Lines().NewRace();
  g_race.director.SetLineSource(
      [](std::string_view situation, const Personality& personality, bool rival, int count) {
        return LineFor(situation, personality, rival, {}, count);
      });
  g_race.drivers.clear();
  g_race.names.assign(g_race.ai_cars.size(), std::string());
  g_race.improved.assign(g_race.ai_cars.size(), false);
  g_gate.Reset();
  LoadMemory();
  // The Quick Race setup gave this race its lap count; a career event does not.
  // A restarted Quick Race has none: its grid tells.
  g_race.quick = g_race_laps.load(std::memory_order_relaxed) > 0 || aicareer::Quick();
  g_race.rivals.Reset();
  // The career's reputation, or a neutral one for a Quick Race.
  g_reputation.set_score(g_race.quick ? 0.0f : g_paddock.reputation);
  REXLOG_INFO("AI reactions: {}", g_race.quick
                                      ? "a Quick Race: everyone starts neutral, nothing is kept"
                                      : "a career race: drivers remember, and this race is kept");
  g_race.name_cursor = 0x10000;
  ResetCamera();
  std::map<uint32_t, int> index;
  for (size_t i = 0; i < g_race.dynamics.size(); ++i) {
    index[g_race.dynamics[i] + kDynCollision] = int(i);
  }
  {
    const std::lock_guard lock(g_input_mutex);
    g_collision_index = std::move(index);
    g_collisions.clear();
  }
  std::string list;
  for (size_t i = 0; i < g_race.ai_cars.size(); ++i) {
    list += std::format(" #{}{} {:08X}/{:08X}", i, i == 0 ? "(player)" : "", g_race.ai_cars[i],
                        g_race.dynamics[i]);
  }
  REXLOG_INFO("AI reactions: {} cars:{}", g_race.ai_cars.size(), list);
}

// The player took the flag: the race goes into the drivers' memory, their driving back to the
// game's, and every reaction ends at once (the cars drive on to the results).
void FinishRace(uint8_t* base, const GuestCall& call) {
  if (aicareer::WantsFinish()) {
    // The season's result: everyone in order, with the gap to the player.
    const double player = g_race.order.Progress(0);
    std::vector<std::pair<int, FinishEntry>> cars;
    for (size_t i = 0; i < g_race.cars.size(); ++i) {
      FinishEntry entry;
      if (i > 0) {
        entry.name = i < g_race.names.size() && !g_race.names[i].empty()
                         ? std::string(OriginalName(g_race.names[i]))
                         : "?";
        entry.gap = g_race.gaps.Gap(player, g_race.order.Progress(i));
        entry.wrongs = g_race.director.Wrongs(i);
      }
      cars.emplace_back(g_race.order.Position(i), std::move(entry));
    }
    std::ranges::stable_sort(cars, {}, &std::pair<int, FinishEntry>::first);
    std::vector<FinishEntry> order;
    for (auto& car : cars) {
      order.push_back(std::move(car.second));
    }
    aicareer::Finish(std::move(order));
  }
  RestoreDrivers(base, call);
  RecordRace(true);
  g_race.finished = true;
  REXLOG_INFO("AI reactions: t={:.1f} the player finished (lap {}, P{}): reactions end",
              g_clock - g_race.started, g_race.order.Laps(0), g_race.order.Position(0));
  const std::lock_guard lock(g_feed_mutex);
  g_feed.Clear();
  g_floating.clear();
  g_bubbles.Clear();
  g_meter.Clear();
}

void StopRace(uint8_t* base, const GuestCall& call, const char* why) {
  RestoreDrivers(base, call);
  if (!g_race.cars.empty()) {
    RecordRace(false);
  }
  aicareer::RaceOver();
  g_race.racing = false;
  g_race.finished = false;
  g_race.recorded = false;
  g_race_laps.store(0, std::memory_order_relaxed);  // the next race's setup sets it again
  if (!g_race.ai_cars.empty()) {
    REXLOG_INFO("AI reactions: race over ({}) after {:.1f} s", why, g_clock - g_race.started);
  }
  g_race.ai_cars.clear();
  g_race.dynamics.clear();
  g_race.cars.clear();
  g_race.names.clear();
  g_race.improved.clear();
  g_race.career.clear();
  g_race.name_cursor = 0;
  {
    const std::lock_guard lock(g_feed_mutex);
    g_floating.clear();
    g_bubbles.Clear();
  }
  const std::lock_guard lock(g_input_mutex);
  g_collision_index.clear();
  g_collisions.clear();
}

// The race's cars still exist (paused, not gone).
bool CarsThere(const uint8_t* base) {
  for (size_t i = 0; i < g_race.ai_cars.size(); ++i) {
    if (Word(base, g_race.ai_cars[i]) != kAiCarVtable ||
        Word(base, g_race.dynamics[i]) != kDynVtable) {
      return false;
    }
  }
  return true;
}

bool ReadCars(const uint8_t* base) {
  g_race.previous_cars = g_race.cars;
  for (size_t i = 0; i < g_race.ai_cars.size(); ++i) {
    const uint32_t car = g_race.ai_cars[i];
    const uint32_t dynamics = g_race.dynamics[i];
    if (Word(base, car) != kAiCarVtable || Word(base, dynamics) != kDynVtable ||
        Word(base, car + kAiCarCollision) != dynamics + kDynCollision) {
      return false;
    }
    CarState& state = g_race.cars[i];
    state.position = LoadVec3(base, dynamics + kDynPosition);
    state.velocity = LoadVec3(base, dynamics + kDynVelocity);
    state.lap_fraction = Float(base, car + kAiCarLapFraction);
  }
  return true;
}

float Speed(const CarState& car) {
  return std::sqrt(car.velocity.x * car.velocity.x + car.velocity.y * car.velocity.y +
                   car.velocity.z * car.velocity.z);
}

// A car's colour for the overlay: its paint when known, else one that stays with its driver.
uint32_t CarColor(int car) {
  if (car < 0) {
    return 0;
  }
  if (size_t(car) < g_race.colors.size() && g_race.colors[size_t(car)] != 0) {
    return g_race.colors[size_t(car)];
  }
  return FallbackColor(size_t(car) < g_race.names.size() ? g_race.names[size_t(car)] : "", car);
}

// How long after a kind word a driver says and gestures nothing sour, contact aside.
constexpr double kKindSeconds = 25.0;

bool Kind(size_t car) { return car < g_race.kind_until.size() && g_clock < g_race.kind_until[car]; }

void React(std::optional<Reaction> reaction) {
  if (!reaction) {
    return;
  }
  if (reaction->car > 0 && size_t(reaction->car) < g_race.kind_until.size()) {
    if (Sour(reaction->cause) && reaction->to_player &&
        (Kind(size_t(reaction->car)) || (FriendOfPlayer(reaction->car) && Pressure(reaction->cause)))) {
      REXLOG_INFO("AI reactions: t={:.2f} P{} (#{}) keeps a sour word back: {}",
                  g_clock - g_race.started, reaction->position, reaction->car, reaction->why);
      return;
    }
    if (Warm(reaction->cause)) {
      g_race.kind_until[size_t(reaction->car)] = g_clock + kKindSeconds;
    }
  }
  if (reaction->car >= 0 && size_t(reaction->car) < g_race.names.size()) {
    reaction->name = g_race.names[size_t(reaction->car)];
  }
  reaction->color = CarColor(reaction->car);
  reaction->friendly = FriendOfPlayer(reaction->car);
  if (reaction->friendly) {
    reaction->rival = false;
  }
  if (reaction->text.empty()) {
    reaction->text = "...";  // never an emoji on its own
  }
  if (IdleTalk(reaction->cause, reaction->to_player) && !RivalOfPlayer(reaction->car) &&
      !reaction->friendly) {
    // Only rivals and friends chat. The others' moods still change.
    REXLOG_INFO("AI reactions: t={:.2f} P{} (#{} {}) keeps quiet: {}", g_clock - g_race.started,
                reaction->position, reaction->car, reaction->name, reaction->why);
    if (REXCVAR_GET(fm4_ai_reactions_behaviour)) {
      g_race.moods.OnReaction(*reaction);
    }
    return;
  }
  // Every reply counts; fewer are shown while others are still fresh.
  ShowGate::Options gate;
  gate.window = std::max(0.0, double(REXCVAR_GET(fm4_ai_reactions_quiet_seconds)));
  gate.chance_after = float(std::clamp(double(REXCVAR_GET(fm4_ai_reactions_repeat_chance)), 0.0, 1.0));
  gate.spacing = std::max(0.0, double(REXCVAR_GET(fm4_ai_reactions_spacing)));
  g_gate.set_options(gate);
  // At most one player-facing reply every few seconds; the player's contact and crashes always.
  const bool urgent = UrgentForPlayer(*reaction);
  const bool facing = reaction->to_player;
  const float chance = g_gate.Chance(g_clock, reaction->priority, facing, urgent);
  const bool shown = g_gate.Admit(g_clock, reaction->priority, facing, urgent);
  REXLOG_INFO("AI reactions: t={:.2f} P{} (#{}{}) {}{} \"{}\": {}{}", g_clock - g_race.started,
              reaction->position, reaction->car,
              reaction->name.empty() ? "" : " " + reaction->name, reaction->EmojiCode(),
              reaction->to_player ? "" : " (to another driver)",
              reaction->text, reaction->why,
              shown ? (chance < 1.0f ? std::format(" (shown, chance {:.2f})", chance) : "")
                    : std::format(" (not shown, chance {:.2f})", chance));
  if (REXCVAR_GET(fm4_ai_reactions_behaviour)) {
    g_race.moods.OnReaction(*reaction);
  }
  if (!shown) {
    return;
  }
  {
    const std::lock_guard lock(g_feed_mutex);
    g_feed.Add(WallSeconds(), *reaction);
    g_bubbles.Add(WallSeconds(), *reaction);
  }
  ShowOverlay(true);
}

std::string LabelOf(int car);

// The season's icons for a car's bubble or mark.
void MarkCareer(FloatingEmote& emote, int car) {
  // Not on the grid: the briefing is up, and its targets can still change.
  if (g_race.racing && car > 0 && size_t(car) < g_race.career.size() &&
      g_race.career[size_t(car)]) {
    const DriverPlan& plan = *g_race.career[size_t(car)];
    emote.heat = plan.heat;
    emote.target = plan.target;
    emote.upgraded = plan.garage_gap > 0;
  }
}

// The emotes over the cars this frame, for the overlay.
void UpdateFloating() {
  std::vector<FloatingEmote> floating;
  const bool markers = REXCVAR_GET(fm4_ai_reactions_markers);
  const bool overhead = REXCVAR_GET(fm4_ai_reactions_overhead);
  if (g_camera.camera && !g_race.cars.empty() && !g_race.finished && (markers || overhead)) {
    const auto place = [&](int car) {
      return car > 0 && size_t(car) < g_race.cars.size()
                 ? PlaceOverCar(*g_camera.camera, g_race.cars[size_t(car)].position)
                 : std::nullopt;
    };
    if (markers) {
      std::string log;
      for (size_t car = 1; car < g_race.cars.size(); ++car) {
        if (const auto at = place(int(car))) {
          const int position = g_race.order.Position(car);
          floating.push_back({true, Emoji::kAngry, position, *at, 1.0f, 1.0f});
          log += std::format(" P{}({:.2f},{:.2f} {:.0f}m)", position, at->x, at->y, at->depth);
        }
      }
      static double next_log = 0;
      if (g_clock >= next_log) {
        next_log = g_clock + 1.0;
        const Vec3 eye = CameraEye(*g_camera.camera);
        const auto& m = g_camera.camera->view;
        REXLOG_INFO("AI reactions: t={:.1f} camera {:08X} eye ({:.1f},{:.1f},{:.1f}) right "
                    "({:.2f},{:.2f},{:.2f}) ahead ({:.2f},{:.2f},{:.2f}) fov {:.1f}; player "
                    "({:.1f},{:.1f},{:.1f}); on screen:{}",
                    g_clock - g_race.started, g_camera.address, eye.x, eye.y, eye.z, m[0], m[4],
                    m[8], m[2], m[6], m[10], g_camera.camera->fov_y_degrees,
                    g_race.cars[0].position.x, g_race.cars[0].position.y,
                    g_race.cars[0].position.z, log);
      }
    }
    if (overhead) {
      std::vector<Bubble> bubbles;
      {
        const std::lock_guard lock(g_feed_mutex);
        bubbles = g_bubbles.Visible(WallSeconds());
      }
      for (const Bubble& bubble : bubbles) {
        if (const auto at = place(bubble.car)) {
          FloatingEmote emote{false, bubble.emoji, g_race.order.Position(size_t(bubble.car)),
                              *at, bubble.alpha, bubble.scale};
          emote.emoji_code = bubble.emoji_code;
          emote.grey = !bubble.to_player;
          emote.name = DriverLabel(bubble.name, emote.position);
          emote.text = bubble.text;
          emote.color = bubble.color;
          emote.rival = bubble.rival;
          emote.friendly = bubble.friendly;
          MarkCareer(emote, bubble.car);
          floating.push_back(std::move(emote));
        }
      }
      // The marks are for the race, not for the menus before it, and a speaking driver's bubble
      // says the same.
      const auto place_mark = [&](int car) {
        return !g_race.racing || std::ranges::find(bubbles, car, &Bubble::car) != bubbles.end()
                   ? std::nullopt
                   : place(car);
      };
      // This race's friends, marked all race.
      for (const int car : g_race.friends.Cars()) {
        if (const auto at = place_mark(car)) {
          FloatingEmote mark{false, Emoji::kAngry, g_race.order.Position(size_t(car)), *at};
          mark.emoji_code = "1f91d";
          mark.friend_marker = true;
          mark.friendly = true;
          mark.color = CarColor(car);
          mark.name = LabelOf(car);
          MarkCareer(mark, car);
          floating.push_back(std::move(mark));
        }
      }
      // This race's rivals, marked all race.
      for (const int car : g_race.rivals.Cars()) {
        if (const auto at = place_mark(car)) {
          FloatingEmote mark{false, Emoji::kAngry, g_race.order.Position(size_t(car)), *at};
          mark.emoji_code = "1f5e1";
          mark.rival_marker = true;
          mark.rival = true;
          mark.color = CarColor(car);
          mark.name = LabelOf(car);
          MarkCareer(mark, car);
          floating.push_back(std::move(mark));
        }
      }
      // The briefing's target, marked all race (on the mark above when there is one).
      for (size_t car = 1; car < g_race.career.size(); ++car) {
        if (!g_race.career[car] || !g_race.career[car]->target || g_race.rivals.Is(int(car)) ||
            g_race.friends.Is(int(car))) {
          continue;
        }
        if (const auto at = place_mark(int(car))) {
          FloatingEmote mark{false, Emoji::kAngry, g_race.order.Position(car), *at};
          mark.emoji_code = "1f3af";
          mark.target_marker = true;
          mark.name = LabelOf(int(car));
          MarkCareer(mark, int(car));
          floating.push_back(std::move(mark));
        }
      }
    }
    // The driver right ahead of the player and right behind: their names, while close enough to
    // matter. A car with a bubble or a mark has its name already.
    if (overhead && g_race.racing) {
      const int player = g_race.order.Position(0);
      for (size_t car = 1; car < g_race.cars.size(); ++car) {
        const int position = g_race.order.Position(car);
        if ((position != player - 1 && position != player + 1) || !NearPlayer(int(car), 80.0f) ||
            std::ranges::any_of(floating, [&](const FloatingEmote& emote) {
              return !emote.marker && emote.position == position;
            })) {
          continue;
        }
        if (const auto at = place(int(car))) {
          FloatingEmote label{false, Emoji::kAngry, position, *at};
          label.name_label = true;
          label.name = LabelOf(int(car));
          if (position == player + 1 && (g_race.charge.Active(car, g_clock) ||
                                         g_race.nerves.Current(car, g_clock) == Nerve::kLockIn)) {
            label.name += " - CLOSING IN";
          }
          if (!label.name.empty()) {
            floating.push_back(std::move(label));
          }
        }
      }
    }
    // The furthest first, so nearer ones draw over them.
    std::stable_sort(floating.begin(), floating.end(),
                     [](const FloatingEmote& a, const FloatingEmote& b) {
                       return a.placement.depth > b.placement.depth;
                     });
  }
  const std::lock_guard lock(g_feed_mutex);
  g_floating = std::move(floating);
}

// The debug view's snapshot, while the "]" key has it on.
void UpdateDebug() {
  if (!g_debug.load(std::memory_order_relaxed)) {
    const std::lock_guard lock(g_feed_mutex);
    g_debug_view.reset();
    return;
  }
  DebugShown view;
  if (g_race.cars.empty() || g_race.finished) {
    view.header = g_race.finished ? "AI DEBUG  (]: hide)  race finished"
                                  : "AI DEBUG  (]: hide)  waiting for a race";
  } else {
    view.header = std::format(
        "AI DEBUG  (]: hide)  t={:.1f}  {}  player P{}  skill {:.2f}  reputation {:.0f} {}  "
        "behaviour {}  show chance {:.2f}",
        g_clock - g_race.started, g_race.racing ? "racing" : "on the grid",
        g_race.order.Position(0), g_race.skill.Skill(), g_reputation.score(),
        Reputation::Label(g_reputation.score()),
        REXCVAR_GET(fm4_ai_reactions_behaviour) ? "on" : "off", g_gate.Chance(g_clock, false));
    for (size_t car = 1; car < g_race.cars.size(); ++car) {
      DebugCar row;
      row.car = int(car);
      row.position = g_race.order.Position(car);
      row.name = car < g_race.names.size() ? g_race.names[car] : std::string();
      const Personality personality =
          car < g_race.personalities.size() ? g_race.personalities[car] : Personality{};
      row.temperament =
          personality.plain ? "plain" : std::string(TemperamentName(personality.temperament));
      row.confidence = personality.confidence;
      row.mood = MoodName(g_race.moods.Get(car, g_clock));
      row.nerve = NerveName(g_race.nerves.Current(car, g_clock));
      row.craft = CraftName(g_race.craft.Current(car, g_clock));
      row.fatigue = g_race.fatigue.Level(car);
      row.sloppy = g_race.fatigue.Sloppy(car, g_clock);
      row.grudge = g_race.director.GrudgeAt(car, g_clock);
      row.respect = g_race.director.Respect(car);
      row.rival = g_race.director.Rival(car);
      row.race_rival = g_race.rivals.Is(int(car));
      row.race_friend = g_race.friends.Is(int(car));
      row.stress = g_race.stress.Level(car);
      row.charging = g_race.charge.Active(car, g_clock);
      row.steer_offset = g_race.steering.Offset(car);
      row.boosted = g_race.stress.Boosted(car, g_clock);
      if (car < g_race.band.size()) {
        row.band = g_race.band[car].pace * g_race.band[car].torque;
      }
      row.improved = car < g_race.improved.size() && g_race.improved[car];
      row.pack = car < g_race.pack.size() && !(g_race.pack[car] == DriveSettings{});
      row.pressed_by = g_race.proximity.PressedBy(car);
      row.alongside = g_race.proximity.Alongside(car);
      row.pressed_seconds = g_race.proximity.PressedSeconds(car, g_clock);
      row.chasing = g_race.proximity.Chasing(car);
      if (car < g_race.drivers.size() && g_race.drivers[car]) {
        const DriveSettings& applied = g_race.drivers[car]->applied;
        row.pace = applied.pace;
        row.aggression = applied.aggression;
        row.clearance = applied.clearance;
        row.torque = applied.torque;
        const Driver& driver = *g_race.drivers[car];
        row.skill = driver.held_braking;
        row.live_torque = driver.live_torque;
        row.resets = int(driver.skill_resets + driver.torque_resets);
      }
      const float dx = g_race.cars[car].position.x - g_race.cars[0].position.x;
      const float dz = g_race.cars[car].position.z - g_race.cars[0].position.z;
      row.distance = std::sqrt(dx * dx + dz * dz);
      view.cars.push_back(std::move(row));
    }
    std::sort(view.cars.begin(), view.cars.end(),
              [](const DebugCar& a, const DebugCar& b) { return a.position < b.position; });
    for (const DebugCar& row : view.cars) {
      view.places.push_back(g_camera.camera ? PlaceOverCar(*g_camera.camera,
                                                           g_race.cars[size_t(row.car)].position)
                                            : std::nullopt);
    }
  }
  const std::lock_guard lock(g_feed_mutex);
  g_debug_view = std::move(view);
}

// The F3 difficulty section's table, four times a second (whether the section is open or not:
// it is a dozen small rows).
std::optional<DifficultyShown> g_difficulty;  // under g_feed_mutex

void UpdateDifficulty() {
  if (g_clock < g_race.next_difficulty) {
    return;
  }
  g_race.next_difficulty = g_clock + 0.25;
  DifficultyShown shown;
  shown.racing = g_race.racing && !g_race.cars.empty() && !g_race.finished;
  shown.player_position = shown.racing ? g_race.order.Position(0) : 0;
  if (shown.racing) {
    for (size_t car = 1; car < g_race.cars.size(); ++car) {
      DifficultyCar row;
      row.position = g_race.order.Position(car);
      row.name = car < g_race.names.size() ? g_race.names[car] : std::string();
      row.gap = car < g_race.gap.size() ? g_race.gap[car] : 0.0;
      if (car < g_race.band.size()) {
        row.band_pace = g_race.band[car].pace;
        row.band_torque = g_race.band[car].torque;
      }
      row.rival = g_race.rivals.Is(int(car));
      if (car < g_race.drivers.size() && g_race.drivers[car]) {
        const Driver& driver = *g_race.drivers[car];
        row.linked = true;
        row.pace = driver.applied.pace;
        row.torque = driver.applied.torque;
        for (int i = 0; i < 4; ++i) {
          row.game_skill[i] = driver.pace[i];
        }
        row.held_braking = driver.held_braking;
        row.held_cornering = driver.held_cornering;
        row.live_torque = driver.live_torque;
        row.max_perf = driver.max_perf;
        row.skill_resets = driver.skill_resets;
        row.torque_resets = driver.torque_resets;
      }
      if (car < g_race.career.size()) {
        row.career = g_race.career[car];
      }
      shown.cars.push_back(std::move(row));
    }
    std::sort(shown.cars.begin(), shown.cars.end(),
              [](const DifficultyCar& a, const DifficultyCar& b) { return a.position < b.position; });
  }
  const std::lock_guard lock(g_feed_mutex);
  g_difficulty = std::move(shown);
}

void LogCars() {
  for (size_t i = 0; i < g_race.cars.size(); ++i) {
    const CarState& car = g_race.cars[i];
    const int pressed = g_race.proximity.PressedBy(i);
    REXLOG_INFO("AI reactions: t={:.1f} #{}{} P{} ({:.1f},{:.1f},{:.1f}) {:.0f} km/h lap {:.4f} "
                "grudge {} fatigue {:.2f} {}{}",
                g_clock - g_race.started, i, i == 0 ? " player" : "", g_race.order.Position(i),
                car.position.x, car.position.y, car.position.z, Speed(car) * 3.6f,
                g_race.order.Progress(i), g_race.director.GrudgeAt(i, g_clock),
                g_race.fatigue.Level(i), NerveName(g_race.nerves.Current(i, g_clock)),
                pressed >= 0 ? std::format(", pressed by #{}{} for {:.1f} s", pressed,
                                           g_race.proximity.Alongside(i) ? " alongside" : "",
                                           g_race.proximity.PressedSeconds(i, g_clock))
                             : std::string());
  }
  REXLOG_INFO("AI reactions: t={:.1f} player skill {:.2f}", g_clock - g_race.started,
              g_race.skill.Skill());
}

bool NearPlayer(int car, float metres) {
  if (car < 0 || size_t(car) >= g_race.cars.size() || g_race.cars.empty()) {
    return false;
  }
  const float dx = g_race.cars[size_t(car)].position.x - g_race.cars[0].position.x;
  const float dz = g_race.cars[size_t(car)].position.z - g_race.cars[0].position.z;
  return dx * dx + dz * dz <= metres * metres;
}

std::string LabelOf(int car) {
  if (car == 0) {
    return "you";
  }
  const std::string name =
      car > 0 && size_t(car) < g_race.names.size() ? g_race.names[size_t(car)] : std::string();
  return DriverLabel(name, g_race.order.Position(size_t(car)));
}

// A gesture over a car: a bubble, no words. Only near the player, and not often.
// `situation`: the lines' gesture.* section to pick the emoji from.
void Gesture(int car, std::string_view situation, Emoji emoji, std::string_view why) {
  if ((!RivalOfPlayer(car) && !FriendOfPlayer(car)) || !NearPlayer(car, 60.0f) ||
      (Kind(size_t(car)) && situation != "gesture.fairfight") || !g_race.field.AdmitGesture(g_clock)) {
    return;
  }
  Reaction reaction;
  reaction.time = g_clock;
  reaction.car = car;
  reaction.position = g_race.order.Position(size_t(car));
  reaction.cause = Cause::kGesture;
  reaction.emoji = emoji;
  reaction.to_player = false;
  if (size_t(car) < g_race.names.size()) {
    reaction.name = g_race.names[size_t(car)];
  }
  reaction.rival = RivalOfPlayer(car);
  reaction.friendly = FriendOfPlayer(car);
  if (const auto line = LineFor(situation, PersonalityOfCar(car), reaction.rival)) {
    reaction.emoji_code = line->emoji;
    reaction.text = line->text;
  }
  if (reaction.text.empty()) {
    reaction.text = "...";  // never an emoji on its own
  }
  reaction.color = CarColor(car);
  REXLOG_INFO("AI reactions: t={:.2f} P{} (#{}) gestures {} \"{}\": {}", g_clock - g_race.started,
              reaction.position, car, reaction.EmojiCode(), reaction.text, why);
  {
    const std::lock_guard lock(g_feed_mutex);
    g_bubbles.Add(WallSeconds(), reaction);
  }
  ShowOverlay(true);
}

void NoteRivalry(int car, float points, std::string_view why, float tone = 0.0f);

// A moment between drivers: grudges and paybacks reach the screen only when big and near the
// player, at most one every 30 s; fair fights with the player count for the reputation.
void HandleField(const FieldEvent& event) {
  REXLOG_INFO("AI reactions: t={:.2f} field: #{} {} #{} (grudge {:.0f})",
              event.time - g_race.started, event.car, FieldMomentName(event.moment), event.other,
              event.grudge);
  if (event.moment == FieldMoment::kFairFight) {
    if (event.car == 0 || event.other == 0) {
      const int ai = event.car == 0 ? event.other : event.car;
      React(g_race.director.OnFairFight(g_clock, ai, g_race.order));
      NoteRivalry(ai, kRivalry.fair_fight, "a long fair fight", 1.0f);
    } else {
      Gesture(event.car, "gesture.fairfight", Emoji::kThumbsUp,
              std::format("a fair fight with #{}", event.other));
    }
    return;
  }
  if (!REXCVAR_GET(fm4_ai_reactions_field) ||
      !(NearPlayer(event.car, 150.0f) || NearPlayer(event.other, 150.0f)) ||
      !g_race.field.AdmitShown(g_clock)) {
    return;
  }
  const bool hit = event.moment == FieldMoment::kHardHit;
  auto reaction = g_race.director.Speak(
      g_clock, event.car, g_race.order, hit ? Cause::kFieldHit : Cause::kFieldPayback,
      hit ? Emoji::kCursing : Emoji::kSmirk,
      FieldLine(event.moment, LabelOf(event.other), g_race.field_random),
      std::format("{} with #{} (grudge {:.0f})", FieldMomentName(event.moment), event.other,
                  event.grudge),
      true);
  if (reaction) {
    // Between drivers: grey and smaller, in the speaker's voice, naming the other.
    reaction->to_player = false;
    if (const auto line = LineFor(hit ? "field.hit" : "field.payback",
                                  PersonalityOfCar(event.car), false, LabelOf(event.other))) {
      reaction->emoji_code = line->emoji;
      reaction->text = line->text;
    }
  }
  React(std::move(reaction));
}

// Now and then a rival or a friend talks on the radio, only when nothing else is showing.
void UpdateRadio() {
  if (!REXCVAR_GET(fm4_ai_reactions_radio)) {
    return;
  }
  std::vector<RadioContext> contexts(g_race.cars.size());
  for (size_t car = 1; car < contexts.size(); ++car) {
    contexts[car].progress = g_race.order.Progress(car);
    contexts[car].fatigue = g_race.fatigue.Level(car);
    contexts[car].catching = g_race.proximity.Chasing(car) >= 0;
    contexts[car].hounded = g_race.proximity.PressedBy(car) >= 0;
    contexts[car].near_player = NearPlayer(int(car), 80.0f);
    contexts[car].position = g_race.order.Position(car);
    contexts[car].car_count = int(contexts.size());
    contexts[car].stress = g_race.stress.Level(car);
    contexts[car].rival = RivalOfPlayer(int(car));
    contexts[car].talks = contexts[car].rival || FriendOfPlayer(int(car));
  }
  const auto call = g_race.radio.Update(g_clock, contexts);
  if (!call) {
    return;
  }
  if (g_gate.Chance(g_clock, false) < 1.0f) {
    REXLOG_INFO("AI reactions: t={:.2f} radio from #{} ({}) skipped: something else is showing",
                g_clock - g_race.started, call->car, RadioTopicName(call->topic));
    return;
  }
  React(g_race.director.Speak(g_clock, call->car, g_race.order, Cause::kRadio, Emoji::kRadio,
                              call->text, std::format("radio: {}", RadioTopicName(call->topic)),
                              false, RadioSituation(call->topic)));
}

std::string CarLabel(size_t car);

// A friend wronged this much is none any longer.
void LoseFriend(int car, std::string_view why) {
  if (!FriendOfPlayer(car) || g_race.friend_lost[size_t(car)]) {
    return;
  }
  // Nothing changes before the flag: the friendship ends with the race (RecordRace).
  g_race.friend_lost[size_t(car)] = 1;
  REXLOG_INFO("AI friends: t={:.2f} {}'s friendship will end after the race: {}",
              g_clock - g_race.started, CarLabel(size_t(car)), why);
}

// Something happened between `car` and the player; `tone` is how clean it was (+1 a clean pass,
// -1 a dirty one). Enough of it over a few races makes a rivalry or a friendship, after the race
// (Paddock::Record).
void NoteRivalry(int car, float points, std::string_view why, float tone) {
  if (car <= 0 || size_t(car) >= g_race.contest.size()) {
    return;
  }
  float& total = g_race.contest[size_t(car)];
  const float add = points * std::max(0.25f, CurrentIntensity().rivals);
  const float counts = PaddockOptions{}.contest;
  if (total < counts && total + add >= counts) {
    REXLOG_INFO("AI rivals: t={:.2f} {} has raced the player enough for this race to count: {}",
                g_clock - g_race.started, CarLabel(size_t(car)), why);
  }
  total += add;
  g_race.tone[size_t(car)] += tone;
}

// Friends: compliments now and then, and moving over when the player closes in.
void UpdateFriends() {
  const Intensity intensity = CurrentIntensity();
  for (const int car : g_race.friends.Cars()) {
    const size_t index = size_t(car);
    if (index >= g_race.yielding.size()) {
      continue;
    }
    const Personality& personality = PersonalityOfCar(car);
    // The player close behind: decide once per chase whether to let them by.
    if (g_race.proximity.PressedBy(index) == 0) {
      if (g_clock >= g_race.yield_until[index]) {
        const float chance = std::clamp(
            FriendYieldChance(personality) * std::max(0.0f, intensity.friends), 0.0f, 0.95f);
        const bool yes =
            std::uniform_real_distribution<float>(0.0f, 1.0f)(g_race.bond_rng) < chance;
        g_race.yielding[index] = yes ? 1 : 0;
        g_race.yield_until[index] = g_clock + FriendOptions{}.yield_seconds;
        REXLOG_INFO("AI friends: t={:.2f} P{} ({}) with the player close behind: {} (chance "
                    "{:.0f}%)",
                    g_clock - g_race.started, g_race.order.Position(index), CarLabel(index),
                    yes ? "moves over to let them by" : "races them", chance * 100);
        if (yes) {
          React(g_race.director.Speak(g_clock, car, g_race.order, Cause::kFriendLetBy,
                                      Emoji::kPray, "Go on, friend.", "a friend lets the player by",
                                      false, "friend.letby"));
        }
      }
    } else if (g_clock >= g_race.yield_until[index] && g_race.yielding[index]) {
      g_race.yielding[index] = 0;
    }
    // Now and then, near the player, a compliment.
    if (g_clock >= g_race.next_compliment[index] && NearPlayer(car, 60.0f)) {
      const FriendOptions options;
      g_race.next_compliment[index] =
          g_clock + std::uniform_real_distribution<double>(options.compliment_min,
                                                           options.compliment_max)(g_race.bond_rng);
      React(g_race.director.Speak(g_clock, car, g_race.order, Cause::kFriendCompliment,
                                  Emoji::kThumbsUp, "Nice driving.", "a friend's compliment",
                                  false, "friend.compliment"));
    }
  }
}

// A driver near the player brings up what an earlier race changed: the drivers it happened to,
// rivals and friends first; one now and then, a few a race, when nothing else is being said.
void UpdateNews() {
  if (g_race.news_left <= 0 || g_clock < g_race.next_news || g_gate.Chance(g_clock, false) < 0.99f) {
    return;
  }
  int speaker = -1;
  for (size_t car = 1; car < g_race.news.size(); ++car) {
    const bool bonded = RivalOfPlayer(int(car)) || FriendOfPlayer(int(car));
    if ((!g_race.news[car].empty() || (bonded && !g_race.player_news.empty())) &&
        NearPlayer(int(car), 60.0f) && (speaker < 0 || bonded)) {
      speaker = int(car);
    }
  }
  if (speaker < 0) {
    return;
  }
  std::string& own = g_race.news[size_t(speaker)];
  const std::string kind = std::exchange(own.empty() ? g_race.player_news : own, {});
  --g_race.news_left;
  g_race.next_news =
      g_clock + std::uniform_real_distribution<double>(15.0, 35.0)(g_race.bond_rng);
  React(g_race.director.Speak(g_clock, speaker, g_race.order, Cause::kSeasonNews, Emoji::kCool,
                              "I remember last time.", "news from an earlier race: " + kind, false,
                              "news." + kind));
}

// Stress and shaking it off, the charge from clear road behind the player, the rubber band and
// new rivals, each frame after the start (PLAN-ai-drivers.md, phase E).
void UpdateDrama(double step_seconds, const std::vector<double>& progress) {
  const bool behaviour = REXCVAR_GET(fm4_ai_reactions_behaviour);
  const Intensity intensity = CurrentIntensity();
  for (const StressEvent& event : g_race.stress.Update(g_clock, step_seconds, g_race.proximity,
                                                       g_race.fatigue, intensity.stress)) {
    const size_t car = size_t(event.car);
    if (event.kind == StressEventKind::kHigh) {
      const int by = g_race.proximity.PressedBy(car);
      REXLOG_INFO("AI reactions: t={:.2f} P{} ({}) is stressed out (stress {:.2f}, pressed by "
                  "#{}; brake mistakes now {:.0f}% a braking point)",
                  g_clock - g_race.started, g_race.order.Position(car), CarLabel(car),
                  event.before, by, Mistakes::Chance(event.before, g_race.mistakes.options()) * 100);
      if (by == 0) {
        auto reaction = g_race.director.Speak(
            g_clock, event.car, g_race.order, Cause::kStressed, Emoji::kAnxious,
            "Too much pressure!", std::format("stressed out ({:.2f})", event.before), true,
            "stress");
        React(std::move(reaction));
      }
      continue;
    }
    if (event.kind == StressEventKind::kFocus) {
      // Nerves settling after a stressful spell: the driver raises their game.
      g_race.nerves.Set(car, Nerve::kFocus, g_clock + g_race.stress.FocusSeconds());
      REXLOG_INFO("AI reactions: t={:.2f} P{} (#{}) calms down and focuses (stress peak {:.2f}, "
                  "now {:.2f})",
                  g_clock - g_race.started, g_race.order.Position(car), car, event.before,
                  event.after);
      if (behaviour && NearPlayer(event.car, 120.0f)) {
        auto reaction = g_race.director.OnNerve(g_clock, event.car, Cause::kFocus, g_race.order);
        if (reaction) {
          reaction->to_player = RivalOfPlayer(event.car) || FriendOfPlayer(event.car);
        }
        React(std::move(reaction));
      }
    } else {
      REXLOG_INFO("AI reactions: t={:.2f} P{} (#{}) shakes it off (stress {:.2f} -> {:.2f})",
                  g_clock - g_race.started, g_race.order.Position(car), car, event.before,
                  event.after);
      if (behaviour && NearPlayer(event.car, 150.0f)) {
        React(g_race.director.Speak(g_clock, event.car, g_race.order, Cause::kShakeItOff,
                                    Emoji::kCool, "Shake it off.",
                                    std::format("shook it off (stress {:.2f} -> {:.2f})",
                                                event.before, event.after),
                                    false, "shake"));
      }
    }
  }
  if (progress.empty()) {
    return;
  }
  g_race.gaps.Update(step_seconds, progress[0]);
  const int player_position = g_race.order.Position(0);
  int behind = -1;  // the car right behind the player
  for (size_t car = 1; car < progress.size(); ++car) {
    if (g_race.order.Position(car) == player_position + 1) {
      behind = int(car);
    }
  }
  g_race.band.assign(progress.size(), DriveSettings{});
  g_race.gap.assign(progress.size(), 0.0);
  g_race.rival_settings.assign(progress.size(), DriveSettings{});
  if (behaviour) {
    UpdateFriends();
    UpdateNews();
  }
  const BandOptions band = aicareer::AdjustBand(CurrentBand());
  g_race.mistakes.SetOptions(CurrentMistakes());
  for (size_t car = 1; car < progress.size(); ++car) {
    const double gap = g_race.gaps.Gap(progress[0], progress[car]);
    g_race.gap[car] = gap;
    if (behaviour) {
      g_race.band[car] = RubberBand(player_position, gap, g_race.rivals.Is(int(car)), band);
      if (gap > 0 && car < g_race.career.size() && g_race.career[car] &&
          g_race.career[car]->catch_up > 1.0f) {
        // A grudge chases harder.
        g_race.band[car] = Magnify(g_race.band[car], g_race.career[car]->catch_up);
      }
      if (g_race.rivals.Is(int(car))) {
        g_race.rival_settings[car] = RivalSettings(gap, NearPlayer(int(car), 30.0f));
      }
    }
    // Time spent close to the player builds a rivalry.
    if (NearPlayer(int(car), kRivalry.close_metres)) {
      NoteRivalry(int(car), kRivalry.close * float(step_seconds),
                  "stayed close to the player");
    }
  }
  if (behind > 0 && behaviour) {
    const double gap = g_race.gaps.Gap(progress[0], progress[size_t(behind)]);
    for (const ChargeEvent& event : g_race.charge.Update(g_clock, behind, gap,
                                                         g_race.personalities, g_race.fatigue)) {
      REXLOG_INFO("AI reactions: t={:.2f} P{} (#{}) charges at the player from {:.1f} s back",
                  g_clock - g_race.started, g_race.order.Position(size_t(event.car)), event.car,
                  event.gap);
      React(g_race.director.Speak(g_clock, event.car, g_race.order, Cause::kComingForYou,
                                  Emoji::kCool, "I'm coming for you!",
                                  std::format("charging from {:.1f} s back", event.gap), true,
                                  "charge"));
    }
  }
  // A grudge this big ends a friendship.
  for (size_t car = 1; car < progress.size(); ++car) {
    if (g_race.director.GrudgeAt(car, g_clock) >= 2) {
      LoseFriend(int(car), std::format("grudge {}", g_race.director.GrudgeAt(car, g_clock)));
    }
  }
}

// Pressure, the player's skill, fatigue and nerves, each frame after the start.
bool SteeringOn();

void UpdatePressure(double step_seconds) {
  g_race.proximity.Update(g_clock, g_race.cars);
  std::vector<double> progress(g_race.cars.size());
  for (size_t i = 0; i < progress.size(); ++i) {
    progress[i] = g_race.order.Progress(i);
  }
  g_race.skill.Update(g_clock, progress);
  for (const FieldEvent& event : g_race.field.Update(g_clock, g_race.proximity, progress)) {
    HandleField(event);
  }
  UpdateRadio();
  g_race.fatigue.Update(g_clock, step_seconds, g_race.proximity);
  UpdateDrama(step_seconds, progress);
  for (const int car : g_race.fatigue.TakeNewlySloppy()) {
    REXLOG_INFO("AI reactions: t={:.2f} P{} (#{}) is tired and gets sloppy (fatigue {:.2f})",
                g_clock - g_race.started, g_race.order.Position(size_t(car)), car,
                g_race.fatigue.Level(size_t(car)));
  }
  const auto events =
      g_race.nerves.Update(g_clock, g_race.proximity, g_race.fatigue, g_race.personalities,
                           g_race.skill.Skill(), g_reputation.score(),
                           CurrentIntensity().nerves);
  for (const NerveEvent& event : events) {
    const size_t car = size_t(event.car);
    const auto weights =
        Nerves::Weights(g_race.personalities[car], g_race.fatigue.Level(car), event.by == 0,
                        g_race.skill.Skill(), g_reputation.score());
    REXLOG_INFO("AI reactions: t={:.2f} P{} (#{}{}) {} ({} #{}; focus {:.2f} fear {:.2f} "
                "nothing {:.2f} back down {:.2f}, fatigue {:.2f}, player skill {:.2f})",
                event.time - g_race.started, g_race.order.Position(car), car,
                car < g_race.names.size() && !g_race.names[car].empty() ? " " + g_race.names[car]
                                                                        : "",
                NerveName(event.nerve), event.nerve == Nerve::kLockIn ? "chasing" : "pressed by",
                event.by, weights[0], weights[1], weights[2], weights[3],
                g_race.fatigue.Level(car), g_race.skill.Skill());
    // Shown only when it is about the player, and only when the driving changes with it.
    if (event.by != 0 || !REXCVAR_GET(fm4_ai_reactions_behaviour)) {
      continue;
    }
    // Backing down with steering on: the driver moves over to let the player by.
    const Cause cause = event.nerve == Nerve::kFocus    ? Cause::kFocus
                        : event.nerve == Nerve::kFear   ? Cause::kFear
                        : event.nerve == Nerve::kLockIn ? Cause::kLockIn
                        : SteeringOn()                  ? Cause::kLetBy
                                                        : Cause::kBackDown;
    React(g_race.director.OnNerve(g_clock, event.car, cause, g_race.order));
  }
  g_race.pack.assign(g_race.cars.size(), DriveSettings{});
  const DriveSettings pack = PackSettings(g_reputation.score());
  for (size_t car = 1; car < g_race.cars.size(); ++car) {
    const float dx = g_race.cars[car].position.x - g_race.cars[0].position.x;
    const float dz = g_race.cars[car].position.z - g_race.cars[0].position.z;
    if (dx * dx + dz * dz <= 30.0f * 30.0f) {
      g_race.pack[car] = pack;
    }
  }
  std::vector<bool> fired_up(g_race.cars.size(), false);
  for (size_t car = 1; car < fired_up.size(); ++car) {
    fired_up[car] = g_race.moods.Get(car, g_clock) == Mood::kFiredUp;
  }
  if (g_race.personalities.size() != g_race.cars.size()) {
    g_race.personalities.resize(g_race.cars.size());
  }
  for (const CraftEvent& event :
       g_race.craft.Update(g_clock, g_race.proximity, progress, g_race.personalities, fired_up,
                           g_reputation.score(), CurrentIntensity().racecraft)) {
    const size_t car = size_t(event.car);
    REXLOG_INFO("AI reactions: t={:.2f} P{} (#{}{}) {} against #{}{}", event.time - g_race.started,
                g_race.order.Position(car), car,
                car < g_race.names.size() && !g_race.names[car].empty() ? " " + g_race.names[car]
                                                                        : "",
                CraftName(event.craft), event.against,
                event.craft == Craft::kDefend
                    ? std::format(" (chance {:.2f})",
                                  Racecraft::DefendChance(g_race.personalities[car], fired_up[car],
                                                          event.against == 0,
                                                          g_reputation.score()))
                    : std::string());
    if (event.against > 0 && event.craft == Craft::kDefend) {
      Gesture(event.against, "gesture.blocked", Emoji::kUnamused,
              std::format("blocked by #{}", event.car));
    }
    if (event.against != 0 || !REXCVAR_GET(fm4_ai_reactions_behaviour)) {
      continue;
    }
    const Cause cause = event.craft == Craft::kYield      ? Cause::kBlueYield
                        : event.craft == Craft::kHoldLine ? Cause::kBlueHold
                                                          : Cause::kDefend;
    React(g_race.director.OnCraft(g_clock, event.car, cause, g_race.order));
  }
}

bool SteeringOn() {
  return REXCVAR_GET(fm4_ai_reactions_behaviour) && REXCVAR_GET(fm4_ai_steering);
}

std::string CarLabel(size_t car) {
  return car < g_race.names.size() && !g_race.names[car].empty()
             ? std::format("#{} {}", car, g_race.names[car])
             : std::format("#{}", car);
}

void LogSteer(const SteerEvent& event) {
  const size_t car = size_t(event.car);
  switch (event.kind) {
    case SteerEvent::Kind::kStart:
      REXLOG_INFO("AI steering: t={:.2f} P{} ({}) starts to {} against #{} (at {:+.1f} m)",
                  event.time - g_race.started, g_race.order.Position(car), CarLabel(car),
                  SteerMoveName(event.move), event.against, event.offset);
      break;
    case SteerEvent::Kind::kEnd:
      REXLOG_INFO("AI steering: t={:.2f} P{} ({}) {} against #{} ends: furthest {:.1f} m, now "
                  "{:+.1f} m, back to the line",
                  event.time - g_race.started, g_race.order.Position(car), CarLabel(car),
                  SteerMoveName(event.move), event.against, event.peak, event.offset);
      break;
    case SteerEvent::Kind::kCancel:
      REXLOG_INFO("AI steering: t={:.2f} P{} ({}) {} against #{} cancelled ({}): furthest "
                  "{:.1f} m, now {:+.1f} m",
                  event.time - g_race.started, g_race.order.Position(car), CarLabel(car),
                  SteerMoveName(event.move), event.against, event.why, event.peak, event.offset);
      break;
  }
}

// How sloppily a driver steers its moves: rookies the most, the timid a little.
float SloppinessOf(const Personality& personality) {
  if (personality.temperament == Temperament::kRookie) {
    return 0.9f;
  }
  return std::clamp((0.5f - personality.confidence) * 1.2f, 0.0f, 0.6f);
}

void SayMistake(const MistakeEvent& event) {
  const size_t car = size_t(event.car);
  const bool late = event.kind == MistakeKind::kLate;
  REXLOG_INFO("AI mistakes: t={:.2f} P{} ({}) brakes too {} (stress {:.2f}, chance {:.0f}%)",
              event.time - g_race.started, g_race.order.Position(car), CarLabel(car),
              late ? "late and runs wide" : "early", event.stress, event.chance * 100);
  if (!NearPlayer(event.car, 80.0f)) {
    return;
  }
  auto reaction = g_race.director.Speak(
      g_clock, event.car, g_race.order, Cause::kMistake, late ? Emoji::kAnxious : Emoji::kUnamused,
      late ? "Too late on the brakes!" : "Braked too early!",
      std::format("braked too {} (stress {:.2f})", late ? "late" : "early", event.stress), false,
      late ? "mistake.late" : "mistake.early");
  if (reaction) {
    reaction->to_player = NearPlayer(event.car, 40.0f);
  }
  React(std::move(reaction));
}

void SayLearned(const LearnEvent& event) {
  const size_t car = size_t(event.car);
  REXLOG_INFO("AI learning: t={:.2f} P{} ({}) learns a corner from the player ({:.0f} km/h "
              "against its {:.0f}; now +{:.1f}% pace, learns at x{:.2f})",
              event.time - g_race.started, g_race.order.Position(car), CarLabel(car),
              event.player_speed * 3.6f, event.speed * 3.6f, event.gain * 100,
              g_race.learning.Rate(car));
  React(g_race.director.Speak(g_clock, event.car, g_race.order, Cause::kLearned, Emoji::kCool,
                              "Watching and learning.",
                              std::format("learned a corner (+{:.1f}% pace)", event.gain * 100),
                              false, "learn"));
}

// Each car's yaw rate, from how its direction of travel turned since the last frame.
void UpdateYaw(double step_seconds) {
  if (g_race.heading.size() != g_race.cars.size()) {
    g_race.heading.assign(g_race.cars.size(), 0.0f);
    g_race.yaw.assign(g_race.cars.size(), 0.0f);
  }
  for (size_t car = 0; car < g_race.cars.size(); ++car) {
    const CarState& state = g_race.cars[car];
    if (Speed(state) < 3.0f || step_seconds <= 0) {
      g_race.yaw[car] = 0.0f;
      continue;
    }
    const float heading = std::atan2(state.velocity.x, -state.velocity.z);
    float turn = heading - g_race.heading[car];
    while (turn > 3.14159265f) turn -= 6.2831853f;
    while (turn < -3.14159265f) turn += 6.2831853f;
    g_race.heading[car] = heading;
    // Left positive, as the steering's left; smoothed over a few frames.
    const float rate = std::clamp(turn / float(step_seconds), -3.0f, 3.0f);
    g_race.yaw[car] += (rate - g_race.yaw[car]) * 0.25f;
  }
}

// E6: blocking and moving aside, stressed drivers' brake-point mistakes and corners learned from
// the player. Decides each car's offset and hands the hook its shift.
void UpdateSteering(const uint8_t* base, double step_seconds) {
  const Intensity intensity = CurrentIntensity();
  const bool moves = REXCVAR_GET(fm4_ai_steering);
  UpdateYaw(step_seconds);
  if (!g_race.cars.empty()) {
    g_race.learning.Player(g_clock, g_race.cars[0].lap_fraction, Speed(g_race.cars[0]),
                           g_race.yaw[0]);
  }
  std::map<uint32_t, TargetShift> shifts;
  for (size_t car = 1; car < g_race.cars.size() && car < g_race.drivers.size(); ++car) {
    // Corners learned from the player (any driver close behind them).
    {
      const float dx = g_race.cars[car].position.x - g_race.cars[0].position.x;
      const float dz = g_race.cars[car].position.z - g_race.cars[0].position.z;
      const float distance = std::sqrt(dx * dx + dz * dz);
      const float behind =
          g_race.order.Progress(0) >= g_race.order.Progress(car) ? distance : -distance;
      if (const auto lesson =
              g_race.learning.Car(g_clock, car, g_race.cars[car].lap_fraction,
                                  Speed(g_race.cars[car]), g_race.yaw[car], behind,
                                  intensity.learning)) {
        SayLearned(*lesson);
      }
    }
    const auto& driver = g_race.drivers[car];
    if (!driver || !driver->follower || !InGuest(driver->follower, 0x400) ||
        Word(base, driver->follower + kFollowerCar) != g_race.ai_cars[car]) {
      continue;
    }
    // A stressed driver's braking points.
    const Personality& personality = PersonalityOfCar(int(car));
    const float brake = Float(base, driver->follower + kFollowerBrake);
    if (const auto mistake = g_race.mistakes.Update(
            g_clock, car, std::isfinite(brake) ? std::clamp(brake, 0.0f, 1.0f) : 0.0f,
            g_race.yaw[car], g_race.stress.Level(car),
            intensity.mistakes * (1.0f + SloppinessOf(personality) * 0.5f))) {
      SayMistake(*mistake);
    }
    SteerInput input;
    input.car = g_race.cars[car];
    input.extra = g_race.mistakes.Wide(car, g_clock);
    input.sloppiness = SloppinessOf(personality);
    input.scale = intensity.steering;
    const int by = g_race.proximity.PressedBy(car);
    if (by >= 0 && size_t(by) < g_race.cars.size()) {
      input.has_chaser = true;
      input.chaser = g_race.cars[size_t(by)];
      input.chaser_index = by;
    }
    // As the driving settings: backing down wins over defending, but not for a rival.
    const Craft craft = CraftOf(car);
    const Nerve nerve = g_race.nerves.Current(car, g_clock);
    const bool guard = craft == Craft::kDefend && g_race.rivals.Is(int(car));
    if (guard && g_race.order.Position(car) < g_race.order.Position(0) && NearPlayer(int(car), 30.0f)) {
      input.has_chaser = true;  // the player, even when not yet close enough to press
      input.chaser = g_race.cars[0];
      input.chaser_index = 0;
    }
    if ((nerve == Nerve::kBackDown && !guard) || craft == Craft::kYield) {
      input.want = SteerMove::kAside;
    } else if (craft == Craft::kDefend) {
      input.want = SteerMove::kBlock;
    }
    if (const std::string test = REXCVAR_GET(fm4_ai_steering_test); !test.empty()) {
      input.want = test == "block" ? SteerMove::kBlock
                   : test == "aside" ? SteerMove::kAside
                                     : SteerMove::kNone;
    }
    if (FriendYielding(car) && by == 0 && input.want != SteerMove::kAside &&
        REXCVAR_GET(fm4_ai_steering_test).empty()) {
      input.want = SteerMove::kAside;  // a friend moving over for the player
    }
    if (!moves) {
      input.want = SteerMove::kNone;  // blocking and letting by switched off: mistakes only
    }
    if (car < g_race.personalities.size()) {
      input.confidence = g_race.personalities[car].confidence;
    }
    input.magnify = g_race.rivals.Is(int(car)) ? 1.5f : 1.0f;
    const float steer = Float(base, driver->follower + kFollowerSteer);
    input.steer = std::isfinite(steer) ? std::clamp(steer, -1.0f, 1.0f) : 0.0f;
    for (const SteerEvent& event : g_race.steering.Update(g_clock, step_seconds, car, input)) {
      LogSteer(event);
    }
    const float offset = g_race.steering.Offset(car);
    const float speed = Speed(input.car);
    if (offset != 0.0f && speed >= 1.0f) {
      // Left of the direction of travel: (-vz, vx).
      shifts[driver->follower] = {-input.car.velocity.z / speed * offset,
                                  input.car.velocity.x / speed * offset};
    }
  }
  static double next_log = 0;
  if (!shifts.empty() && g_clock >= next_log) {
    next_log = g_clock + 1.0;
    std::string list;
    for (size_t car = 1; car < g_race.cars.size(); ++car) {
      if (const float offset = g_race.steering.Offset(car); offset != 0.0f) {
        list += std::format(" #{}:{:+.2f}/{:.0f}", car, offset, Speed(g_race.cars[car]) * 3.6f);
      }
    }
    uint64_t applied;
    {
      const std::lock_guard lock(g_shift_mutex);
      applied = g_shifts_applied;
    }
    REXLOG_INFO("AI steering: t={:.1f} offsets (m/km/h):{}; targets moved {}",
                g_clock - g_race.started, list, applied);
  }
  const std::lock_guard lock(g_shift_mutex);
  g_shifts = std::move(shifts);
}

void CancelSteering(const Contact& contact) {
  const bool wall = contact.b < 0;
  for (const int car : {contact.a, contact.b}) {
    if (car <= 0) {
      continue;
    }
    for (const SteerEvent& event : g_race.steering.Cancel(
             g_clock, size_t(car), wall ? "hit the wall" : std::format("contact with #{}",
                                                                       car == contact.a
                                                                           ? contact.b
                                                                           : contact.a),
             wall)) {
      LogSteer(event);
    }
  }
}

}  // namespace

bool Enabled() { return REXCVAR_GET(fm4_ai_reactions); }

bool CustomNames() { return Enabled() && REXCVAR_GET(fm4_ai_custom_names); }


void SetRaceLaps(int laps) {
  g_race_laps.store(laps, std::memory_order_relaxed);
  REXLOG_INFO("AI reactions: the next race is {} laps", laps);
}

void NoteAiCar(uint32_t ai_car) {
  if (!Enabled()) {
    return;
  }
  const std::lock_guard lock(g_input_mutex);
  if (g_ai_cars.size() < 256) {
    g_ai_cars.insert(ai_car);
  }
}

void NoteAiDriver(uint32_t meta) {
  if (!Enabled()) {
    return;
  }
  const std::lock_guard lock(g_input_mutex);
  if (g_ai_drivers.size() < 256) {
    g_ai_drivers.insert(meta);
  }
}

void NoteCar(uint32_t dynamics) {
  if (!Enabled()) {
    return;
  }
  const std::lock_guard lock(g_input_mutex);
  g_stepped[dynamics] = g_clock;
}

void NoteCollision(uint32_t a, uint32_t b, float intensity) {
  if (!Enabled()) {
    return;
  }
  const std::lock_guard lock(g_input_mutex);
  if (g_collision_index.empty() || g_collisions.size() >= 1024) {
    return;
  }
  const auto ia = g_collision_index.find(a);
  const auto ib = b ? g_collision_index.find(b) : g_collision_index.end();
  if (ia == g_collision_index.end() || (b && ib == g_collision_index.end())) {
    return;  // a car or object not in the race
  }
  const int index_a = ia->second;
  const int index_b = b ? ib->second : -1;
  if (index_a != 0 && index_b != 0) {
    return;  // only the player's contacts matter
  }
  ContactSample sample;
  sample.time = g_clock;
  sample.a = index_a;
  sample.b = index_b;
  sample.intensity = intensity;
  g_collisions.push_back(sample);
}

void SteerTarget(uint8_t* base, uint32_t r1, uint32_t point, uint32_t follower) {
  if (point != r1 + 144) {
    return;  // not the stack copy: the line's own data, never written
  }
  const std::lock_guard lock(g_shift_mutex);
  const auto it = g_shifts.find(follower);
  if (it == g_shifts.end()) {
    return;
  }
  const auto add = [&](uint32_t address, float by) {
    uint32_t word;
    std::memcpy(&word, base + address, 4);
    word = std::byteswap(std::bit_cast<uint32_t>(std::bit_cast<float>(std::byteswap(word)) + by));
    std::memcpy(base + address, &word, 4);
  };
  add(point, it->second.x);
  add(point + 8, it->second.z);
  ++g_shifts_applied;
}

namespace {
void TickRace(uint8_t* base, double step_seconds, const GuestCall& call);

// Where the mod's time goes, logged every 5 s while a race runs: the game thread's update and
// the overlay's drawing (on the UI thread).
struct PerfWindow {
  double started = 0;  // wall seconds
  uint64_t ticks = 0, draws = 0;
  double tick_ms = 0, tick_max = 0, draw_ms = 0, draw_max = 0;
};
std::mutex g_perf_mutex;
PerfWindow g_perf;

void LogPerf(double now) {
  PerfWindow window;
  {
    const std::lock_guard lock(g_perf_mutex);
    if (g_perf.started == 0) {
      g_perf.started = now;
      return;
    }
    if (now - g_perf.started < 5.0) {
      return;
    }
    window = g_perf;
    g_perf = PerfWindow{now};
  }
  const double seconds = now - window.started;
  if (!g_race.active) {
    return;
  }
  REXLOG_INFO("AI reactions: perf over {:.1f} s: {:.1f} game ticks/s, update {:.3f} ms mean "
              "{:.2f} ms max; overlay {:.1f} draws/s, {:.3f} ms mean {:.2f} ms max",
              seconds, window.ticks / seconds, window.ticks ? window.tick_ms / window.ticks : 0.0,
              window.tick_max, window.draws / seconds,
              window.draws ? window.draw_ms / window.draws : 0.0, window.draw_max);
}
}  // namespace

void NoteOverlayDraw(double milliseconds) {
  const std::lock_guard lock(g_perf_mutex);
  ++g_perf.draws;
  g_perf.draw_ms += milliseconds;
  g_perf.draw_max = std::max(g_perf.draw_max, milliseconds);
}

std::optional<DifficultyShown> VisibleDifficulty() {
  const std::lock_guard lock(g_feed_mutex);
  return g_difficulty;
}

void Tick(uint8_t* base, double step_seconds, const GuestCall& call) {
  if (!Enabled()) {
    return;
  }
  const auto started = std::chrono::steady_clock::now();
  TickRace(base, step_seconds, call);
  const double ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
  {
    const std::lock_guard lock(g_perf_mutex);
    ++g_perf.ticks;
    g_perf.tick_ms += ms;
    g_perf.tick_max = std::max(g_perf.tick_max, ms);
  }
  LogPerf(WallSeconds());
}

namespace {
void TickRace(uint8_t* base, double step_seconds, const GuestCall& call) {
  std::vector<uint32_t> stepped;
  {
    const std::lock_guard lock(g_input_mutex);
    g_clock += step_seconds;
    std::erase_if(g_stepped, [](const auto& entry) { return g_clock - entry.second > 2.0; });
    for (const auto& [dynamics, time] : g_stepped) {
      stepped.push_back(dynamics);
    }
  }
  aicareer::Tick(base);
  if (aicareer::TakeNewGrid() && g_race.active) {
    // A new race, or a restart: the same cars may come back at the same addresses.
    StopRace(base, call, "a new grid");
    g_race.active = false;
  }
  if (g_race.racing && !g_race.finished && aicareer::PostRace()) {
    FinishRace(base, call);  // a race whose laps are not known: the post-race menu ends it
  }
  static bool career_shown = false;
  const bool career_showing = aicareer::Showing(WallSeconds());
  const bool career_gone = career_shown && !career_showing;
  career_shown = career_showing;
  // Paused: the cars stop stepping but are still there. The race goes on afterwards; the debug
  // view keeps its last frame so it can be read.
  if (stepped.empty() && g_race.active && !g_race.ai_cars.empty() && CarsThere(base) &&
      (!g_race.paused || g_clock - g_race.paused_since < 1800.0)) {
    if (!g_race.paused) {
      g_race.paused = true;
      g_race.paused_since = g_clock;
      ClearShifts();
      REXLOG_INFO("AI reactions: t={:.2f} paused (the cars stopped stepping)",
                  g_clock - g_race.started);
      const std::lock_guard lock(g_feed_mutex);
      if (g_debug_view) {
        g_debug_view->header += "  PAUSED";
      }
    }
    bool shown;
    {
      const std::lock_guard lock(g_feed_mutex);
      shown = g_debug_view.has_value();
    }
    if (g_debug.load(std::memory_order_relaxed) != shown) {
      // ] pressed while paused: the view of the moment the race stopped.
      UpdateDebug();
      const std::lock_guard lock(g_feed_mutex);
      if (g_debug_view) {
        g_debug_view->header += "  PAUSED";
      }
    }
    if (g_debug.load(std::memory_order_relaxed) || career_showing) {
      ShowOverlay(true);
    } else if (career_gone) {
      ShowOverlay(false);
    }
    return;
  }
  if (g_race.paused && !stepped.empty()) {
    g_race.paused = false;
    REXLOG_INFO("AI reactions: t={:.2f} resumed after {:.1f} s paused", g_clock - g_race.started,
                g_clock - g_race.paused_since);
  }
  UpdateDebug();
  UpdateDifficulty();
  bool overlay_needed;
  {
    const std::lock_guard lock(g_feed_mutex);
    overlay_needed = g_feed.Active(WallSeconds()) || g_bubbles.Active(WallSeconds()) ||
                     !g_floating.empty() || g_meter.Visible(WallSeconds()).has_value() ||
                     g_debug_view.has_value() || career_showing ||
                     !aicareerspike::Panel().empty();
  }
  if (overlay_needed) {
    ShowOverlay(true);
  } else {
    ShowOverlay(false);
  }

  if (stepped.empty()) {
    if (g_race.active) {
      StopRace(base, call, "cars stopped");
      g_race.active = false;
    }
    return;
  }
  if (!g_race.active) {
    g_race.active = true;
    g_race.started = g_clock;
    g_race.next_roster_check = g_clock + 1.0;  // let every car's first steps come in
    g_race.next_log = g_clock;
    return;
  }
  if (g_clock >= g_race.next_roster_check) {
    g_race.next_roster_check = g_clock + 1.0;
    // A check that finds no race keeps the one there is (a car can miss a step now and then);
    // it ends when a car goes away or the cars stop stepping.
    auto [ai_cars, dynamics] = FindCars(base, stepped);
    if (!ai_cars.empty() && ai_cars != g_race.ai_cars) {
      if (!g_race.ai_cars.empty()) {
        StopRace(base, call, "the cars changed");
      }
      StartRace(std::move(ai_cars), std::move(dynamics));
    }
  }
  if (g_race.ai_cars.empty()) {
    return;
  }
  if (!ReadCars(base)) {
    StopRace(base, call, "a car went away");
    return;
  }
  if (g_race.finished) {
    return;
  }
  UpdateCamera(base, g_race.cars[0].position, Speed(g_race.cars[0]));
  SearchNames(base);
  if (g_race.name_cursor == 0 && !g_race.racing && g_race.quick && aicareer::QuickWaits()) {
    BriefQuickRace();
  }
  UpdateFloating();
  if (!g_race.racing) {
    // The cars settling on the grid touch: nothing counts before the player sets off.
    {
      const std::lock_guard lock(g_input_mutex);
      g_collisions.clear();
    }
    // Nor behind the post-race menu: those cars are a replay's or rolling to a stop.
    if (Speed(g_race.cars[0]) < kRaceStartSpeed || aicareer::PostRace()) {
      return;
    }
    g_race.racing = true;
    g_race.set_off = g_clock;
    g_race.mood_test_done = false;
    g_race.order.Reset(g_race.cars.size());
    g_race.proximity.Reset(g_race.cars.size());
    g_race.skill.Reset();
    g_race.fatigue.Reset(g_race.cars.size());
    g_race.nerves.Reset(g_race.cars.size());
    g_race.craft.Reset(g_race.cars.size());
    {
      SteeringOptions steering;
      steering.max_offset = float(std::clamp(REXCVAR_GET(fm4_ai_steering_max), 0.0, 8.0));
      g_race.steering = Steering(steering);
      g_race.steering.Reset(g_race.cars.size());
    }
    ClearShifts();
    g_race.mistakes.Reset(g_race.cars.size());
    g_race.learning.Reset(g_race.personalities);
    g_race.field.Reset(g_race.cars.size());
    g_race.radio.Reset(g_clock);
    if (REXCVAR_GET(fm4_ai_reactions_behaviour)) {
      LinkDrivers(base);
    }
    REXLOG_INFO("AI reactions: t={:.2f} the player set off (reputation {:.1f}, {})",
                g_clock - g_race.started, g_reputation.score(),
                Reputation::Label(g_reputation.score()));
    {
      const std::lock_guard lock(g_feed_mutex);
      g_meter.ShowStart(WallSeconds(), g_reputation.score());
    }
    // The briefing's last word on the targets is in now.
    for (size_t i = 1; i < g_race.career.size() && i < g_race.names.size(); ++i) {
      TakePlan(i);
    }
    TakeNews();
    aicareer::SetOff(WallSeconds());
    ShowOverlay(true);
    React(g_race.director.OnStart(g_clock, g_race.order));
    if (REXCVAR_GET(fm4_ai_reactions_debug_view) && !g_debug.load()) {
      g_debug.store(true);
      REXLOG_INFO("AI reactions: debug view on (fm4_ai_reactions_debug_view)");
    }
  }

  std::vector<ContactSample> samples;
  {
    const std::lock_guard lock(g_input_mutex);
    samples.swap(g_collisions);
  }
  for (ContactSample& sample : samples) {
    if (sample.a >= 0 && sample.b >= 0) {
      const std::vector<CarState>& before =
          g_race.previous_cars.size() == g_race.cars.size() ? g_race.previous_cars : g_race.cars;
      const auto [aggressor, closing] = BlameContact(sample.a, before[size_t(sample.a)], sample.b,
                                                     before[size_t(sample.b)]);
      sample.aggressor = aggressor;
      sample.closing_speed = closing;
      sample.shared =
          SharedBlame(before[size_t(sample.a)], before[size_t(sample.b)]);
    }
    g_race.merger.Note(sample);
  }
  for (const Contact& contact : g_race.merger.Flush(g_clock)) {
    REXLOG_INFO("AI reactions: t={:.2f} contact #{} with {}: {:.2f} s, {} sounds, peak {:.1f}, "
                "closing {:.1f} m/s, driven by #{}",
                contact.end - g_race.started, contact.a,
                contact.b < 0 ? std::string("the world") : std::format("#{}", contact.b),
                contact.end - contact.start, contact.samples, contact.peak_intensity,
                contact.closing_speed, contact.aggressor);
    g_race.fatigue.OnContact(contact.a);
    g_race.fatigue.OnContact(contact.b);
    g_race.stress.OnContact(contact.a);
    g_race.stress.OnContact(contact.b);
    for (const FieldEvent& event : g_race.field.OnContact(contact)) {
      HandleField(event);
    }
    CancelSteering(contact);
    if (contact.a == 0 || contact.b == 0) {
      NoteRivalry(contact.a == 0 ? contact.b : contact.a, kRivalry.contact,
                  "contact with the player", -0.5f);
    }
    React(g_race.director.OnContact(contact, g_race.order, g_race.cars));
  }
  for (const Overtake& overtake : g_race.order.Update(g_clock, g_race.cars)) {
    REXLOG_INFO("AI reactions: t={:.2f} #{} passed #{} (player now P{})",
                overtake.time - g_race.started, overtake.passer, overtake.passed,
                g_race.order.Position(0));
    auto reaction = g_race.director.OnOvertake(overtake, g_race.order);
    // A pass with the player builds a rivalry; a dirty one more.
    if (overtake.passer == 0 || overtake.passed == 0) {
      const int other = overtake.passer == 0 ? overtake.passed : overtake.passer;
      const bool dirty = reaction && (reaction->cause == Cause::kDirtyPass ||
                                      reaction->cause == Cause::kPayback ||
                                      reaction->cause == Cause::kGrudgePass);
      NoteRivalry(other,
                  dirty ? kRivalry.dirty_pass : kRivalry.clean_pass,
                  dirty ? "a dirty pass with the player" : "a pass with the player",
                  dirty ? -1.0f : 1.0f);
      // A friend passed cleanly by the player: a compliment instead.
      if (!dirty && overtake.passer == 0 && FriendOfPlayer(other) && reaction) {
        if (const auto line = LineFor("friend.pass", PersonalityOfCar(other), false, {})) {
          reaction->text = line->text;
          reaction->emoji_code = line->emoji;
          reaction->why += " [friend.pass]";
        }
      }
    }
    React(std::move(reaction));
  }
  // A Quick Race's laps come from its setup, a career race's from the season's table.
  const int setup_laps = g_race_laps.load(std::memory_order_relaxed);
  const int run_laps = aicareer::RunLaps();  // with the extra lap
  if (const int laps = run_laps > 0 ? run_laps : setup_laps > 0 ? setup_laps : aicareer::Laps();
      laps > 0 && g_race.order.Laps(0) >= laps) {
    FinishRace(base, call);
    return;
  }
  React(g_race.director.OnNear(g_clock, g_race.order, g_race.cars));
  UpdatePressure(step_seconds);
  if (REXCVAR_GET(fm4_ai_reactions_behaviour)) {
    UpdateSteering(base, step_seconds);
  }
  UpdateReputation();
  if (REXCVAR_GET(fm4_ai_reactions_behaviour)) {
    const std::string test = REXCVAR_GET(fm4_ai_reactions_behaviour_test);
    if (!test.empty() && !g_race.mood_test_done && g_clock - g_race.set_off >= 5.0) {
      g_race.mood_test_done = true;
      const Cause cause = test == "sorry"  ? Cause::kAiHitPlayer
                          : test == "room" ? Cause::kCleanPass
                                           : Cause::kDirtyPass;
      REXLOG_INFO("AI reactions: behaviour test: every AI driver as after {}", test);
      for (size_t car = 1; car < g_race.cars.size(); ++car) {
        Reaction reaction;
        reaction.time = g_clock;
        reaction.car = int(car);
        reaction.cause = cause;
        g_race.moods.OnReaction(reaction);
      }
    }
    UpdateMoods(base, call);
    HoldDrivers(base, call);
  }
  if (REXCVAR_GET(fm4_ai_reactions_log) && g_clock >= g_race.next_log) {
    g_race.next_log = g_clock + 1.0;
    LogCars();
  }
}
}  // namespace

void SetOverlayHost(std::function<void(bool show)> host) {
  const std::lock_guard lock(g_feed_mutex);
  g_overlay_host = std::move(host);
  g_overlay_shown = false;
}

void SetMemoryFile(const std::filesystem::path& path) { g_memory_path = path; }

std::string PlayerName(const uint8_t* base, uint32_t player) {
  if (!InGuest(player, kPlayerCar + 4) || !Committed(base, player, kPlayerCar + 4) ||
      !Committed(base, player + kPlayerName, 4)) {
    return {};
  }
  return DriverName(RawPlayerName(base, player));
}

Paddock PastMemory() {
  LoadMemory();
  const std::lock_guard lock(g_past_mutex);
  return g_past;
}

bool QuickRaceNext() { return g_race_laps.load(std::memory_order_relaxed) > 0; }

std::optional<CareerMark> CareerMarkFor(uint32_t dynamics) {
  if (!g_race.racing || g_race.finished) {
    return std::nullopt;
  }
  const auto it = std::ranges::find(g_race.dynamics, dynamics);
  const size_t car = size_t(it - g_race.dynamics.begin());
  if (it == g_race.dynamics.end() || car >= g_race.career.size()) {
    return std::nullopt;
  }
  CareerMark mark;
  mark.friendly = g_race.friends.Is(int(car));
  mark.rival = RivalOfPlayer(int(car));
  if (mark.friendly || mark.rival) {
    mark.name = LabelOf(int(car));
  }
  if (g_race.career[car]) {
    const DriverPlan& plan = *g_race.career[car];
    mark.heat = plan.heat;
    mark.target = plan.target;
    mark.upgrades = std::max(0, plan.garage_gap);
  }
  return mark;
}

namespace {
std::mutex g_frame_counter_mutex;
std::function<uint64_t()> g_frame_counter;
}  // namespace

void SetGuestFrameCounter(std::function<uint64_t()> counter) {
  const std::lock_guard lock(g_frame_counter_mutex);
  g_frame_counter = std::move(counter);
}

uint64_t GuestFrames() {
  const std::lock_guard lock(g_frame_counter_mutex);
  return g_frame_counter ? g_frame_counter() : 0;
}

void ToggleDebug() {
  if (!Enabled()) {
    return;
  }
  const bool on = !g_debug.load();
  g_debug.store(on);
  REXLOG_INFO("AI reactions: debug view {}", on ? "on" : "off");
  if (on) {
    ShowOverlay(true);
  }
}

bool DebugOn() { return g_debug.load(); }

std::optional<DebugShown> VisibleDebug() {
  const std::lock_guard lock(g_feed_mutex);
  return g_debug_view;
}

std::optional<ReputationShown> VisibleReputation() {
  const std::lock_guard lock(g_feed_mutex);
  const auto view = g_meter.Visible(WallSeconds());
  if (!view) {
    return std::nullopt;
  }
  return ReputationShown{view->score, view->change, view->alpha};
}

std::vector<FeedLine> VisibleLines() {
  const std::lock_guard lock(g_feed_mutex);
  return g_feed.Visible(WallSeconds());
}

std::vector<FloatingEmote> FloatingEmotes() {
  const std::lock_guard lock(g_feed_mutex);
  return g_floating;
}

}  // namespace fm4_static_recomp::aireactions
