// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <functional>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The AI reactions mod's logic (SPIKE-ai-emotes.md, phase 1): contacts, overtakes and the AI
// drivers' replies, with no game memory or UI in it. src/ai_reactions.cpp feeds it the cars as
// the game has them and draws what it answers.
namespace fm4_static_recomp::aireactions {

struct Vec3 {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
};

// One car as the game has it this frame. Index 0 of a race's car list is the player.
struct CarState {
  Vec3 position;          // metres, y up
  Vec3 velocity;          // metres per second
  float lap_fraction = 0;  // 0 to 1 along the lap (CAICar+0x868)
};

// The emoji the feed can show, one image each (assets/twemoji).
enum class Emoji : uint8_t {
  kAngry,       // 1f620
  kRage,        // 1f621
  kCursing,     // 1f92c
  kUnamused,    // 1f612
  kTriumph,     // 1f624
  kGrimacing,   // 1f62c
  kSweatSmile,  // 1f605
  kThumbsUp,    // 1f44d
  kClap,        // 1f44f
  kSmirk,       // 1f60f
  kWave,        // 1f44b
  kJoy,         // 1f602
  kCollision,   // 1f4a5
  kShrug,       // 1f937: a racing incident
  kAnxious,     // 1f630: fear
  kPray,        // 1f64f: thanks
  kShield,      // 1f6e1: defending
  kRadio,       // 1f4fb: radio chatter
  kCool,        // 1f60e: focus
  kHandshake,   // 1f91d: a fair fight
  kCount,
};

// The Twemoji file name (code point) of an emoji, as in assets/twemoji/<name>.png.
std::string_view EmojiCodePoint(Emoji emoji);
// A short ASCII name for logs.
std::string_view EmojiName(Emoji emoji);

// --- Contacts -------------------------------------------------------------------------------

// What one collision sound call says, its cars as indices into the race's car list
// (-1 is the world: a wall or a barrier).
struct ContactSample {
  double time = 0;
  int a = -1;
  int b = -1;
  float intensity = 0;  // the sound's impact strength (11 to 26 seen)
  // Who drove into whom at this sample (BlameContact), when both are cars.
  int aggressor = -1;
  float closing_speed = 0;  // m/s, along the line between the cars
  float shared = 0;         // SharedBlame
};

// A contact once it has gone quiet: the samples of one pair merged.
struct Contact {
  int a = -1;
  int b = -1;  // -1: the world
  double start = 0;
  double end = 0;
  float peak_intensity = 0;
  int samples = 0;
  // From the sample with the highest closing speed.
  int aggressor = -1;
  float closing_speed = 0;
  float shared = 0;
};

// Who drove into whom: the car whose velocity points more into the other. Returns the index
// given for that car and the closing speed (m/s, never negative).
std::pair<int, float> BlameContact(int a, const CarState& car_a, int b, const CarState& car_b);
// How evenly two cars drove into each other: the smaller speed into the other over the larger,
// 0 when only one of them did. Near 1 is a racing incident.
float SharedBlame(const CarState& car_a, const CarState& car_b);

// The collision sound fires every frame during a scrape: merges one pair's samples until
// `quiet_seconds` pass without one.
class ContactMerger {
 public:
  explicit ContactMerger(double quiet_seconds = 0.5) : quiet_seconds_(quiet_seconds) {}

  void Note(const ContactSample& sample);
  // The contacts quiet since `now - quiet_seconds`, oldest first.
  std::vector<Contact> Flush(double now);
  void Clear() { open_.clear(); }

 private:
  double quiet_seconds_;
  std::map<std::pair<int, int>, Contact> open_;
};

// --- Race order and overtakes ---------------------------------------------------------------

struct Overtake {
  double time = 0;
  int passer = -1;
  int passed = -1;
};

// Counts laps from the lap fraction and tells when an AI car and the player swap places.
class RaceOrder {
 public:
  struct Options {
    // A swap must hold this long, so side by side cars do not trade places every frame.
    double hold_seconds = 0.75;
    // ...and happen with the cars this close (metres): a lap fraction jump far away (a reset
    // to the track, a rewind) is not a pass.
    float max_distance = 30.0f;
    // Seconds before the same pair can swap again.
    double pair_cooldown = 4.0;
  };

  RaceOrder() : RaceOrder(Options{}) {}
  explicit RaceOrder(Options options) : options_(options) {}

  // A new race: cars[0] is the player.
  void Reset(size_t car_count);
  // One frame. Returns the swaps that held since the last call.
  std::vector<Overtake> Update(double time, const std::vector<CarState>& cars);

  // Laps plus the lap fraction.
  double Progress(size_t car) const { return car < cars_.size() ? cars_[car].progress : 0.0; }
  // Laps completed since the start line (0 on the first lap).
  int Laps(size_t car) const { return car < cars_.size() ? cars_[car].laps : 0; }
  // 1 for the leader.
  int Position(size_t car) const;
  size_t car_count() const { return cars_.size(); }

 private:
  struct Car {
    bool seen = false;
    float last_fraction = 0;
    int laps = 0;
    double progress = 0;
    // Relative to the player: +1 ahead, -1 behind.
    int side = 0;
    int pending_side = 0;
    double pending_since = 0;
    double last_swap = -1e9;
  };

  Options options_;
  std::vector<Car> cars_;
};

// --- Reactions ------------------------------------------------------------------------------

// What a reply answers.
enum class Cause : uint8_t {
  kContact,          // a brush, or no one to blame
  kPlayerRammed,     // the player drove into the car
  kAiTouchedPlayer,  // the car touched the player
  kAiHitPlayer,      // the car hit the player hard
  kCleanPass,        // the player passed it cleanly
  kDirtyPass,        // the player passed it right after hitting it
  kGrudgePass,       // the player passed it, and it holds a grudge
  kAiPassed,         // it passed the player
  kPayback,          // it passed the player, holding a grudge
  kWallLaugh,        // the player hit a wall near it
  kRacingIncident,   // a hit both drove into: no one's fault
  kFlareUp,          // an old grudge, the player near again
  kRivalGreeting,    // a rival from earlier races, at the start
  kFocus,            // under the player's pressure, raises their game
  kFear,             // under the player's pressure, rattled
  kBackDown,         // under the player's pressure, lets them through
  kLockIn,           // chasing the player, raises their game
  kGiveBack,         // the player gave back a place taken by contact
  kNoGiveBack,       // ... and did not, in time
  kBlueYield,        // being lapped: lets the player by
  kBlueHold,         // being lapped: makes the player work for it
  kDefend,           // chased by the player: shuts the door
  kFieldHit,         // another AI driver hit it hard
  kFieldPayback,     // it got past an AI driver that wronged it
  kFairFight,        // a long, clean fight with the player
  kRadio,            // radio chatter
  kGesture,          // a gesture over the car, no words
  kShakeItOff,       // high on stress: shakes it off
  kComingForYou,     // clear road behind the player: charges
  kLetBy,            // scared, the player close behind: moves aside
  kStressed,         // stress high: says so
  kMistake,          // a stressed driver gets a braking point wrong
  kLearned,          // took a corner faster after seeing the player do it
  kFriendCompliment, // a friend compliments the player
  kFriendLetBy,      // a friend moves over for the player
  kSeasonNews,       // brings up what an earlier race changed between it and the player
};

// What the player did, for their reputation: every one, replied to or not.
enum class Conduct : uint8_t { kCleanPass, kRam, kHardRam, kDirtyPass, kGiveBack, kFairFight };
// Talk that answers nothing the player did: only rivals and friends do that. `to_player` false is
// between other drivers.
bool IdleTalk(Cause cause, bool to_player);
// Kind words, sour ones, and the sour ones that answer only being chased.
bool Warm(Cause cause);
bool Sour(Cause cause);
bool Pressure(Cause cause);
struct ConductEvent {
  double time = 0;
  int car = -1;
  Conduct conduct = Conduct::kCleanPass;
  float closing = 0;  // m/s, of a ram
};

// --- Personalities --------------------------------------------------------------------------

enum class Temperament : uint8_t { kHothead, kGentleman, kRookie, kVeteran, kSulker, kCount };
std::string_view TemperamentName(Temperament temperament);

// How a driver takes things. The defaults are the plain driver the mod had before.
struct Personality {
  Temperament temperament = Temperament::kVeteran;
  bool plain = true;                // no temperament's words
  float grudge_gain = 1.0f;         // grudge added per wrong
  double grudge_fade_seconds = 60;  // a point of grudge fades after this long without a wrong
  float respect_gain = 1.0f;        // respect added per clean pass
  float confidence = 0.5f;          // 0 timid to 1 bold
  float mood_length = 1.0f;         // a factor on how long moods last
  int fired_up_grudge = 2;          // a ram fires it up from this grudge on
  bool apologises = true;           // drops back after hitting the player
  bool flares = false;              // an old grudge flares up when the player is near again
  bool operator==(const Personality&) const = default;
};
Personality PersonalityOf(Temperament temperament);
// The same name always gives the same driver.
Personality PersonalityFor(std::string_view name);

struct Reaction {
  double time = 0;
  int car = -1;      // the AI car that reacts
  int position = 0;  // its race position then
  std::string name;  // its driver's name, when known
  Cause cause = Cause::kContact;
  bool priority = false;  // one that matters most (a hard hit, a dirty pass, a third strike)
  int grudge = 0;  // the car's grudge after this
  Emoji emoji = Emoji::kAngry;
  std::string emoji_code;  // a Twemoji code point from the lines; empty: `emoji`'s
  std::string text;
  std::string why;  // for the log
  bool to_player = true;  // aimed at the player (in colour); else between others (grey, smaller)
  bool rival = false;     // said by a rival of the player's
  bool friendly = false;  // said by a friend of the player's
  uint32_t color = 0;     // the car's colour, 0xRRGGBB; 0: not known
  // The code point to draw.
  std::string_view EmojiCode() const;
};

// Where the words come from (src/ai_lines.cpp): a line for a situation in the voice of a driver
// with `personality` (a rival of the player's or not), with {n} as `count`. Nothing: the
// Director's own words.
struct SpokenLine {
  std::string emoji;
  std::string text;
};
using LineSource = std::function<std::optional<SpokenLine>(
    std::string_view situation, const Personality& personality, bool rival, int count)>;
// The lines' situation for a cause, when the caller names none.
std::string_view SituationFor(Cause cause);

// Turns contacts and overtakes into AI replies, and remembers who the player has wronged.
class Director {
 public:
  struct Options {
    // A car replies at most this often (it still remembers what happened)...
    double car_cooldown = 3.0;
    // ...except for what matters most (a hard hit, a dirty pass, a third strike).
    double priority_gap = 1.0;
    // A hit is medium or hard by closing speed (m/s) or by the sound's impact strength,
    // whichever says more: after a short tap the cars have already parted when it is seen.
    float medium_closing = 2.0f;
    float hard_closing = 5.0f;
    float medium_intensity = 25.0f;
    float hard_intensity = 50.0f;
    // A pass this soon after the player hit that car is a dirty pass.
    double dirty_pass_window = 5.0;
    double give_back_seconds = 10.0;  // to give back a place taken by contact
    // A wall hit this strong makes the nearest AI car laugh, if one is this close (metres).
    float wall_laugh_intensity = 30.0f;  // scraping along a wall is about 16
    float wall_laugh_distance = 60.0f;
    double wall_laugh_cooldown = 20.0;
    // Picks the words among each reply's variations; 0 seeds from the system.
    uint32_t seed = 0;
    // A contact this evenly shared (SharedBlame) is a racing incident.
    float incident_share = 0.5f;
    // An old grudge flares up when the player comes this close (metres) after being this far,
    // at most once per `flare_gap` seconds per car.
    float flare_near = 12.0f;
    float flare_far = 40.0f;
    double flare_gap = 30.0;
  };

  Director() : Director(Options{}) {}
  explicit Director(Options options);

  void Reset(size_t car_count);

  // `order` gives the race positions; `cars` the cars at the time of the call.
  std::optional<Reaction> OnContact(const Contact& contact, const RaceOrder& order,
                                    const std::vector<CarState>& cars);
  std::optional<Reaction> OnOvertake(const Overtake& overtake, const RaceOrder& order);
  // Each frame: an old grudge may flare up as the player comes near again.
  std::optional<Reaction> OnNear(double time, const RaceOrder& order,
                                 const std::vector<CarState>& cars);

  void SetPersonality(size_t car, const Personality& personality);
  const Personality& PersonalityOfCar(size_t car) const;

  // What this driver brings from earlier races (Paddock): a rival flares up like a hothead.
  // `beaten_last`: the player finished ahead of them last time.
  void Remember(size_t car, double time, float grudge, float respect, float rivalry, bool rival,
                bool beaten_last);
  // At the start: the fiercest rival says hello.
  std::optional<Reaction> OnStart(double time, const RaceOrder& order);
  // A driver's nerves answering the player's pressure (`cause`: kFocus, kFear, kBackDown or
  // kLockIn).
  std::optional<Reaction> OnNerve(double time, int car, Cause cause, const RaceOrder& order);
  // Racecraft against the player (`cause`: kBlueYield, kBlueHold or kDefend).
  std::optional<Reaction> OnCraft(double time, int car, Cause cause, const RaceOrder& order);
  // Words of the caller's own (the field, the radio), under the usual per-car cooldown;
  // `situation` picks lines from the line source when there is one.
  std::optional<Reaction> Speak(double time, int car, const RaceOrder& order, Cause cause,
                                Emoji emoji, std::string text, std::string why,
                                bool priority = false, std::string_view situation = {}) {
    return Reply(time, car, order, cause, emoji, std::move(text), std::move(why), priority,
                 situation);
  }
  // Where the words come from; none: the Director's own.
  void SetLineSource(LineSource source) { lines_ = std::move(source); }
  // A rival in this race (at most two, src/ai_drama.h): stronger words.
  void SetRaceRival(size_t car, bool rival) {
    if (car < cars_.size()) cars_[car].race_rival = rival;
  }
  bool RaceRival(size_t car) const { return car < cars_.size() && cars_[car].race_rival; }
  // A long, clean fight with the player is over: respect, and the player's reputation.
  std::optional<Reaction> OnFairFight(double time, int car, const RaceOrder& order);
  // Whether the player owes `car` a place taken by contact.
  bool Owed(size_t car, double time) const {
    return car < cars_.size() && cars_[car].owed && time <= cars_[car].give_back_until;
  }
  // The player's conduct since the last call.
  std::vector<ConductEvent> TakeConduct() { return std::exchange(conduct_, {}); }
  // The grudge, unrounded, faded by `time`.
  float GrudgeValue(size_t car, double time) const;
  // Rams and dirty passes by the player this race.
  int Wrongs(size_t car) const { return car < cars_.size() ? cars_[car].wrongs : 0; }

  // How much this car holds against the player, as it was after the last wrong.
  int Grudge(size_t car) const;
  // The same, faded by `time`.
  int GrudgeAt(size_t car, double time) const;
  // How many times the player drove into this car.
  int Hits(size_t car) const { return car < cars_.size() ? cars_[car].hits : 0; }
  float Respect(size_t car) const { return car < cars_.size() ? cars_[car].respect : 0.0f; }
  bool Rival(size_t car) const { return car < cars_.size() && cars_[car].rival; }

 private:
  struct CarMemory {
    Personality personality;
    float grudge = 0;               // as of last_wrong
    double last_wrong = -1e9;
    int hits = 0;
    float respect = 0;
    double last_player_hit = -1e9;  // the player drove into this car
    double last_reply = -1e9;
    uint32_t replies = 0;
    bool close_by = false;          // the player close by (OnNear)
    double last_flare = -1e9;
    int wrongs = 0;
    float rivalry = 0;
    bool rival = false;
    bool beaten_last = false;
    double give_back_until = -1e9;  // the player owes this car a place until then
    bool owed = false;
    bool race_rival = false;
  };

  float FadedGrudge(const CarMemory& memory, double time) const;
  void Wrong(CarMemory& memory, double time, float amount = 1.0f);
  // The car's words for `cause` if its temperament has some (most of the time), else `texts`.
  std::string Say(const CarMemory& memory, Cause cause, std::span<const std::string_view> texts);

  // 0 light, 1 medium, 2 hard.
  int Severity(const Contact& contact) const;
  std::optional<Reaction> Reply(double time, int car, const RaceOrder& order, Cause cause,
                                Emoji emoji, std::string text, std::string why,
                                bool priority = false, std::string_view situation = {},
                                int count = 0);
  static const Personality kPlain;

  // One of `texts` at random, never the one this list gave last time.
  std::string Pick(std::span<const std::string_view> texts);

  Options options_;
  std::vector<CarMemory> cars_;
  LineSource lines_;
  double last_wall_laugh_ = -1e9;
  std::mt19937 random_;
  std::map<const std::string_view*, size_t> last_pick_;
  std::vector<ConductEvent> conduct_;
};

// --- How many replies are shown -------------------------------------------------------------

// Every reply still counts (log, moods); this decides which are shown. Each reply shown in the
// last `window` seconds makes the next one less likely to be: `chance_after` to the power of how
// many there were. Replies that matter most are shown with `priority_chance`.
class ShowGate {
 public:
  struct Options {
    double window = 8.0;
    float chance_after = 0.35f;
    float priority_chance = 1.0f;
    // Player-facing replies: at most one in this many seconds, priority or not, unless urgent
    // (the player's contact or crash, always shown).
    double spacing = 2.5;
    uint32_t seed = 0;  // 0 seeds from the system
  };

  ShowGate() : ShowGate(Options{}) {}
  explicit ShowGate(Options options);

  void set_options(const Options& options) { options_ = options; }
  void Reset() {
    shown_.clear();
    last_facing_ = -1e9;
  }
  // The chance a reply at `time` would be shown. `facing`: said to the player; `urgent`: about
  // the player's contact or crash, shown whatever else.
  float Chance(double time, bool priority, bool facing = false, bool urgent = false);
  // Rolls for a reply at `time`; remembers it if shown.
  bool Admit(double time, bool priority, bool facing = false, bool urgent = false);

 private:
  Options options_;
  std::mt19937 random_;
  std::vector<double> shown_;
  double last_facing_ = -1e9;
};
// A reply about the player's contact or crash: always shown.
bool UrgentForPlayer(const Reaction& reaction);

// --- The feed -------------------------------------------------------------------------------

// The lines on screen, newest last, each with how opaque it is now.
struct FeedLine {
  int position = 0;
  std::string name;  // empty when unknown
  Emoji emoji = Emoji::kAngry;
  std::string text;
  float alpha = 1.0f;
  std::string emoji_code;  // the Twemoji code point to draw
  bool to_player = true;   // false: between others, drawn grey and smaller
  bool rival = false;
  uint32_t color = 0;      // the car's colour, 0xRRGGBB; 0: not known
  bool friendly = false;   // a friend of the player's
};

// One AI driver's state for the debug view (the "]" key).
struct DebugCar {
  int car = 0;
  int position = 0;
  std::string name;
  std::string temperament;  // "plain" until the name is known
  float confidence = 0.5f;
  std::string mood;         // MoodName
  std::string nerve;        // NerveName
  std::string craft;        // CraftName
  float fatigue = 0;
  bool sloppy = false;
  int grudge = 0;
  float respect = 0;
  bool rival = false;
  bool race_rival = false;  // one of this race's (at most two) rivals
  bool race_friend = false;  // one of this race's (at most two) friends
  float stress = 0;
  bool charging = false;
  float steer_offset = 0;  // E6: metres left (+) or right (-) of the line
  bool boosted = false;     // just shook it off
  float band = 1;           // the rubber band's pace x torque
  bool improved = false;    // a rival the player beat last race
  bool pack = false;        // near the player, answering their reputation
  int pressed_by = -1;      // the car close behind or alongside, or -1
  bool alongside = false;
  double pressed_seconds = 0;
  int chasing = -1;         // the car it is close behind, or -1
  float pace = 1;           // the settings applied now
  std::optional<float> aggression;
  std::optional<float> clearance;
  float torque = 1;
  float skill = 0;          // the braking skill held in the car (0: none)
  float live_torque = 1;    // the car's torque factor now
  int resets = 0;           // times the game changed the held skill or torque back
  float distance = 0;       // metres from the player
};
// A line of the debug table, and the short tag over the car.
std::string DebugRow(const DebugCar& car);
std::string DebugTag(const DebugCar& car);

// A driver's name as the game stores it (UTF-16, e.g. "(AI) M. Collins") for the screen:
// UTF-8, without the "(AI) " mark.
std::string DriverName(std::u16string_view raw);

// What the feed shows for a driver: its name, or its race position ("P5") if the name is not
// known.
std::string DriverLabel(const std::string& name, int position);
// A colour for a car whose paint is not known, the same for a name every race: distinct,
// saturated and never the grey of AI-to-AI lines. 0xRRGGBB.
uint32_t FallbackColor(std::string_view name, int car);
// Black or white text over `color`, whichever reads better.
bool DarkTextOn(uint32_t color);

class Feed {
 public:
  struct Options {
    size_t max_lines = 4;
    double lifetime = 6.0;
    double fade_in = 0.2;
    double fade_out = 0.8;
  };

  Feed() : Feed(Options{}) {}
  explicit Feed(Options options) : options_(options) {}

  // `now` is a clock of the caller's (seconds); the feed only compares its values.
  void Add(double now, const Reaction& reaction);
  std::vector<FeedLine> Visible(double now) const;
  // True while any line is still on screen.
  bool Active(double now) const;
  void Clear() { lines_.clear(); }

 private:
  struct Line {
    double added = 0;
    FeedLine line;
  };
  Options options_;
  std::vector<Line> lines_;
};

// --- Emotes over the cars (phase 2) ---------------------------------------------------------

// The game's camera (Rev 1: a view matrix followed by the vertical field of view in degrees,
// the aspect ratio and the near and far planes; SPIKE-ai-emotes.md, phase 2).
struct Camera {
  // Row vectors, as Direct3D: view space = [world 1] * view, +z ahead of the camera.
  std::array<float, 16> view{};
  float fov_y_degrees = 0;
  float aspect = 0;
  float near_plane = 0;
  float far_plane = 0;
};

// The 20 floats as the game keeps them, or nothing if they are not a camera.
std::optional<Camera> ParseCamera(const std::array<float, 20>& values);
// Where the camera is in the world.
Vec3 CameraEye(const Camera& camera);

// A point on screen: x and y from 0 to 1 from the top left, depth in metres ahead.
struct ScreenPoint {
  float x = 0;
  float y = 0;
  float depth = 0;
};
// Nothing for a point behind the camera or too close to it.
std::optional<ScreenPoint> Project(const Camera& camera, const Vec3& world);

// Where an emote goes over a car, and how big it is.
struct Placement {
  float x = 0;     // its centre, 0 to 1 across the screen
  float y = 0;     // its centre, 0 to 1 down the screen
  float size = 0;  // as a fraction of the screen's height
  float depth = 0;
};
struct PlaceOptions {
  float lift = 1.7f;        // metres above the car's position
  float world_size = 1.2f;  // metres across, before the clamps
  float min_size = 0.05f;
  float max_size = 0.12f;
  float min_depth = 0.6f;  // nearer than this the car is beside the camera, not in view
  float max_depth = 250.0f;
  float margin = 0.05f;  // how far off screen the car's middle (or the point over it) may be
  float edge = 0.03f;      // the emote's centre is kept this far inside the sides and bottom
  float top_room = 0.14f;  // and this far below the top, so the speech box over it fits
};
std::optional<Placement> PlaceOverCar(const Camera& camera, const Vec3& car,
                                      const PlaceOptions& options = {});

// The emote over each AI car that replied: one per car, the newest kept.
struct Bubble {
  int car = -1;
  Emoji emoji = Emoji::kAngry;
  float alpha = 1.0f;
  float scale = 1.0f;  // pops in a little bigger, then settles
  std::string emoji_code;
  bool to_player = true;
  std::string name;
  std::string text;      // the words, always with the emoji
  uint32_t color = 0;    // the car's colour, 0xRRGGBB; 0: not known
  bool rival = false;
  bool friendly = false;
};

class Bubbles {
 public:
  struct Options {
    double lifetime = 3.5;
    double fade_in = 0.12;
    double pop = 0.35;
    double fade_out = 0.6;
  };

  Bubbles() : Bubbles(Options{}) {}
  explicit Bubbles(Options options) : options_(options) {}

  void Add(double now, const Reaction& reaction);
  std::vector<Bubble> Visible(double now) const;
  bool Active(double now) const;
  void Clear() { bubbles_.clear(); }

 private:
  Options options_;
  struct Entry {
    double added = 0;
    Emoji emoji = Emoji::kAngry;
    std::string emoji_code;
    bool to_player = true;
    std::string name;
    std::string text;
    uint32_t color = 0;
    bool rival = false;
    bool friendly = false;
  };
  std::map<int, Entry> bubbles_;  // by car
};

// --- Behaviour (phase 3) ---------------------------------------------------------------------

// How an AI driver is driving because of the player, for a while after a reply.
enum class Mood : uint8_t {
  kNormal,
  kSorry,       // it hit the player: drops back and gives room
  kGivingRoom,  // the player passed it cleanly: lets the pass stand
  kFiredUp,     // the player wronged it: more torque and aggression
};
std::string_view MoodName(Mood mood);

// What to change in the driver (SPIKE-ai-emotes.md, phase 3 and R1: braking and cornering are
// read live and can only slow a car; aggression and car clearance shape passing; torque,
// set through the meta driver's setter, speeds it up: x2 is about +4% pace, x1.3 about +2%).
struct DriveSettings;
// A rival the player beat last race comes back sharper.
DriveSettings ImprovedRivalSettings();
// `mood`'s changes over a driver's own `base`.
DriveSettings Combine(const DriveSettings& base, const DriveSettings& mood);

// The braking or cornering skill the mod holds a driver at, written into its line follower every
// tick (the game re-rolls it at random between min and max whenever the driver changes driving
// state, PLAN-ai-drivers.md, hold test). Max when the car is far enough behind the player (as the
// game does, DistBehindForMaxPerf), otherwise the middle of the range; never below floor; then
// times scale (the AI skill setting) and pace (the mod's moods and boosts).
float HeldSkill(float min, float max, bool far_behind, float floor, float scale, float pace);

// The debug view's sliders: a factor on each AI behaviour's strength (1: as designed, 0: off).
struct Intensity {
  float moods = 1;      // moods after a reply (sorry, room, fired up)
  float nerves = 1;     // focus, fear, backing down, lock-in
  float racecraft = 1;  // defending and blue flags: how often
  float steering = 1;   // how far blocks and moves aside go
  float stress = 1;     // how fast stress builds
  float mistakes = 1;   // brake-point mistakes: how often
  float charge = 1;     // coming for the player
  float band = 1;       // the rubber band
  float rivals = 1;     // rivals' boosts and aggression
  float pack = 1;       // the pack's answer to the reputation
  float learning = 1;   // learning corners from the player
  float friends = 1;    // the odds of a friend (not a rival), and of a friend letting the player by
  float boosts = 1;     // all artificial boosts at once: learning, rubber band, shake-off, charging, rivals
  bool operator==(const Intensity&) const = default;
};
// Each slider: its label and its field.
struct IntensitySlider {
  const char* label;
  float Intensity::*field;
};
inline constexpr IntensitySlider kIntensitySliders[] = {
    {"Moods", &Intensity::moods},           {"Nerves", &Intensity::nerves},
    {"Defend / blue flags", &Intensity::racecraft},
    {"Block / let-by distance", &Intensity::steering},
    {"Stress build-up", &Intensity::stress}, {"Brake mistakes", &Intensity::mistakes},
    {"Charging", &Intensity::charge},       {"Rubber band", &Intensity::band},
    {"Rivals", &Intensity::rivals},         {"Pack", &Intensity::pack},
    {"Corner learning", &Intensity::learning}, {"Friends", &Intensity::friends},
    {"All boosts (x)", &Intensity::boosts},
};

struct DriveSettings {
  float pace = 1.0f;                // a factor on braking and cornering skill
  std::optional<float> aggression;  // 0 to 1; nothing keeps the game's
  std::optional<float> clearance;   // metres to other cars; nothing keeps the game's
  float torque = 1.0f;              // a factor on the car's torque (capped at 2.5)
  bool operator==(const DriveSettings&) const = default;
};
DriveSettings SettingsFor(Mood mood);

class Moods {
 public:
  struct Options {
    double sorry_seconds = 8.0;   // after a hard hit on the player
    double touch_seconds = 4.0;   // after a touch
    double room_seconds = 5.0;    // after the player's clean pass
    double fired_up_seconds = 20.0;
    double flare_seconds = 10.0;  // an old grudge flaring up
    // (a ram fires a car up from its personality's fired_up_grudge on; all moods last its
    // mood_length times these)
  };

  Moods() : Moods(Options{}) {}
  explicit Moods(Options options) : options_(options) {}

  void Reset(size_t car_count);
  void SetPersonality(size_t car, const Personality& personality);
  void OnReaction(const Reaction& reaction);
  Mood Get(size_t car, double now) const;

 private:
  struct State {
    Mood mood = Mood::kNormal;
    double until = 0;
    Personality personality;
  };
  void Set(int car, Mood mood, double from, double seconds);

  Options options_;
  std::vector<State> cars_;
};

}  // namespace fm4_static_recomp::aireactions
