// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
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
};

// Who drove into whom: the car whose velocity points more into the other. Returns the index
// given for that car and the closing speed (m/s, never negative).
std::pair<int, float> BlameContact(int a, const CarState& car_a, int b, const CarState& car_b);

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

struct Reaction {
  double time = 0;
  int car = -1;      // the AI car that reacts
  int position = 0;  // its race position then
  Emoji emoji = Emoji::kAngry;
  std::string text;
  std::string why;  // for the log
};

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
    // A wall hit this strong makes the nearest AI car laugh, if one is this close (metres).
    float wall_laugh_intensity = 30.0f;  // scraping along a wall is about 16
    float wall_laugh_distance = 60.0f;
    double wall_laugh_cooldown = 20.0;
  };

  Director() : Director(Options{}) {}
  explicit Director(Options options) : options_(options) {}

  void Reset(size_t car_count);

  // `order` gives the race positions; `cars` the cars at the time of the call.
  std::optional<Reaction> OnContact(const Contact& contact, const RaceOrder& order,
                                    const std::vector<CarState>& cars);
  std::optional<Reaction> OnOvertake(const Overtake& overtake, const RaceOrder& order);

  // How many times the player has wronged this car (rams, dirty passes).
  int Grudge(size_t car) const { return car < cars_.size() ? cars_[car].grudge : 0; }

 private:
  struct CarMemory {
    int grudge = 0;
    double last_player_hit = -1e9;  // the player drove into this car
    double last_reply = -1e9;
    uint32_t replies = 0;
  };

  // 0 light, 1 medium, 2 hard.
  int Severity(const Contact& contact) const;
  std::optional<Reaction> Reply(double time, int car, const RaceOrder& order, Emoji emoji,
                                std::string text, std::string why, bool priority = false);

  Options options_;
  std::vector<CarMemory> cars_;
  double last_wall_laugh_ = -1e9;
};

// --- The feed -------------------------------------------------------------------------------

// The lines on screen, newest last, each with how opaque it is now.
struct FeedLine {
  int position = 0;
  Emoji emoji = Emoji::kAngry;
  std::string text;
  float alpha = 1.0f;
};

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

}  // namespace fm4_static_recomp::aireactions
