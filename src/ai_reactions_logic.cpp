// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ai_reactions_logic.h"

#include <algorithm>
#include <cmath>

#include <format>

namespace fm4_static_recomp::aireactions {

namespace {

struct EmojiInfo {
  std::string_view code_point;
  std::string_view name;
};

constexpr std::array<EmojiInfo, size_t(Emoji::kCount)> kEmoji = {{
    {"1f620", "angry"},
    {"1f621", "rage"},
    {"1f92c", "cursing"},
    {"1f612", "unamused"},
    {"1f624", "triumph"},
    {"1f62c", "grimacing"},
    {"1f605", "sweat-smile"},
    {"1f44d", "thumbs-up"},
    {"1f44f", "clap"},
    {"1f60f", "smirk"},
    {"1f44b", "wave"},
    {"1f602", "joy"},
    {"1f4a5", "collision"},
}};

Vec3 Sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }

float Distance(const CarState& a, const CarState& b) { return Length(Sub(a.position, b.position)); }

// One of `texts`, a different one each time a car replies.
template <size_t N>
std::string Pick(const std::array<std::string_view, N>& texts, uint32_t turn) {
  return std::string(texts[turn % N]);
}

}  // namespace

std::string_view EmojiCodePoint(Emoji emoji) {
  return size_t(emoji) < kEmoji.size() ? kEmoji[size_t(emoji)].code_point : std::string_view{};
}

std::string_view EmojiName(Emoji emoji) {
  return size_t(emoji) < kEmoji.size() ? kEmoji[size_t(emoji)].name : std::string_view{"?"};
}

std::pair<int, float> BlameContact(int a, const CarState& car_a, int b, const CarState& car_b) {
  Vec3 line = Sub(car_b.position, car_a.position);
  float length = Length(line);
  if (length < 1e-3f) {
    // On top of each other: the line is the relative motion.
    line = Sub(car_a.velocity, car_b.velocity);
    length = Length(line);
    if (length < 1e-3f) {
      return {a, 0.0f};
    }
  }
  const Vec3 dir{line.x / length, line.y / length, line.z / length};
  // How fast each car moves into the other.
  const float into_b = Dot(car_a.velocity, dir);
  const float into_a = -Dot(car_b.velocity, dir);
  const float closing = std::max(0.0f, into_b + into_a);
  return {into_b >= into_a ? a : b, closing};
}

void ContactMerger::Note(const ContactSample& sample) {
  int a = sample.a;
  int b = sample.b;
  if (a < 0 && b < 0) {
    return;
  }
  // A car first; two cars in index order.
  if (a < 0 || (b >= 0 && b < a)) {
    std::swap(a, b);
  }
  Contact& contact = open_[{a, b}];
  if (contact.samples == 0) {
    contact.a = a;
    contact.b = b;
    contact.start = sample.time;
    contact.aggressor = sample.aggressor;
    contact.closing_speed = sample.closing_speed;
  }
  contact.end = std::max(contact.end, sample.time);
  contact.peak_intensity = std::max(contact.peak_intensity, sample.intensity);
  if (sample.closing_speed > contact.closing_speed) {
    contact.closing_speed = sample.closing_speed;
    contact.aggressor = sample.aggressor;
  }
  ++contact.samples;
}

std::vector<Contact> ContactMerger::Flush(double now) {
  std::vector<Contact> done;
  for (auto it = open_.begin(); it != open_.end();) {
    if (now - it->second.end >= quiet_seconds_) {
      done.push_back(it->second);
      it = open_.erase(it);
    } else {
      ++it;
    }
  }
  std::sort(done.begin(), done.end(),
            [](const Contact& x, const Contact& y) { return x.start < y.start; });
  return done;
}

void RaceOrder::Reset(size_t car_count) { cars_.assign(car_count, Car{}); }

int RaceOrder::Position(size_t car) const {
  if (car >= cars_.size()) {
    return 0;
  }
  int position = 1;
  for (size_t other = 0; other < cars_.size(); ++other) {
    if (other != car && (cars_[other].progress > cars_[car].progress ||
                         (cars_[other].progress == cars_[car].progress && other < car))) {
      ++position;
    }
  }
  return position;
}

std::vector<Overtake> RaceOrder::Update(double time, const std::vector<CarState>& cars) {
  if (cars.size() != cars_.size()) {
    Reset(cars.size());
  }
  for (size_t i = 0; i < cars.size(); ++i) {
    Car& car = cars_[i];
    const float fraction = cars[i].lap_fraction;
    if (!car.seen) {
      // A car on the grid behind the line is at the end of the lap before the first.
      car.laps = fraction > 0.5f ? -1 : 0;
      car.seen = true;
    } else {
      const float delta = fraction - car.last_fraction;
      if (delta < -0.5f) {
        ++car.laps;
      } else if (delta > 0.5f) {
        --car.laps;
      }
    }
    car.last_fraction = fraction;
    car.progress = car.laps + double(fraction);
  }

  std::vector<Overtake> overtakes;
  if (cars.empty()) {
    return overtakes;
  }
  const double player = cars_[0].progress;
  for (size_t i = 1; i < cars.size(); ++i) {
    Car& car = cars_[i];
    const double gap = car.progress - player;
    if (gap == 0.0) {
      continue;
    }
    const int side = gap > 0.0 ? 1 : -1;
    if (car.side == 0) {
      car.side = side;
      continue;
    }
    if (side == car.side) {
      car.pending_side = 0;
      continue;
    }
    if (car.pending_side != side) {
      car.pending_side = side;
      car.pending_since = time;
      continue;
    }
    if (time - car.pending_since < options_.hold_seconds) {
      continue;
    }
    car.side = side;
    car.pending_side = 0;
    const bool close = Distance(cars[i], cars[0]) <= options_.max_distance;
    if (close && time - car.last_swap >= options_.pair_cooldown) {
      overtakes.push_back(side > 0 ? Overtake{time, int(i), 0} : Overtake{time, 0, int(i)});
    }
    car.last_swap = time;
  }
  return overtakes;
}

void Director::Reset(size_t car_count) {
  cars_.assign(car_count, CarMemory{});
  last_wall_laugh_ = -1e9;
}

int Director::Severity(const Contact& contact) const {
  const int by_speed = contact.closing_speed >= options_.hard_closing     ? 2
                       : contact.closing_speed >= options_.medium_closing ? 1
                                                                          : 0;
  const int by_impact = contact.peak_intensity >= options_.hard_intensity     ? 2
                        : contact.peak_intensity >= options_.medium_intensity ? 1
                                                                              : 0;
  return std::max(by_speed, by_impact);
}

std::optional<Reaction> Director::Reply(double time, int car, const RaceOrder& order, Emoji emoji,
                                        std::string text, std::string why, bool priority) {
  if (car <= 0 || size_t(car) >= cars_.size()) {
    return std::nullopt;
  }
  CarMemory& memory = cars_[car];
  if (time - memory.last_reply < (priority ? options_.priority_gap : options_.car_cooldown)) {
    return std::nullopt;
  }
  memory.last_reply = time;
  ++memory.replies;
  Reaction reaction;
  reaction.time = time;
  reaction.car = car;
  reaction.position = order.Position(size_t(car));
  reaction.emoji = emoji;
  reaction.text = std::move(text);
  reaction.why = std::move(why);
  return reaction;
}

std::optional<Reaction> Director::OnContact(const Contact& contact, const RaceOrder& order,
                                            const std::vector<CarState>& cars) {
  if (cars_.size() != order.car_count()) {
    Reset(order.car_count());
  }
  const double time = contact.end;
  if (contact.a == 0 && contact.b < 0) {
    // The player into a wall: the nearest AI car behind laughs.
    if (contact.peak_intensity < options_.wall_laugh_intensity ||
        time - last_wall_laugh_ < options_.wall_laugh_cooldown || cars.empty()) {
      return std::nullopt;
    }
    int nearest = -1;
    float nearest_distance = options_.wall_laugh_distance;
    for (size_t i = 1; i < cars.size(); ++i) {
      const float distance = Distance(cars[i], cars[0]);
      if (distance < nearest_distance) {
        nearest = int(i);
        nearest_distance = distance;
      }
    }
    if (nearest < 0) {
      return std::nullopt;
    }
    static constexpr std::array<std::string_view, 3> kLaugh = {"Ouch!", "Nice wall.",
                                                               "That'll buff out."};
    auto reply = Reply(time, nearest, order, Emoji::kJoy,
                       Pick(kLaugh, cars_[nearest].replies),
                       std::format("player hit a wall, peak {:.1f}, {:.0f} m away",
                                   contact.peak_intensity, nearest_distance));
    if (reply) {
      last_wall_laugh_ = time;
    }
    return reply;
  }
  if (contact.a != 0 || contact.b <= 0 || size_t(contact.b) >= cars_.size()) {
    return std::nullopt;  // AI against AI, or AI against the world
  }
  const int ai = contact.b;
  CarMemory& memory = cars_[ai];
  const int severity = Severity(contact);
  const std::string detail =
      std::format("{}, closing {:.1f} m/s, peak {:.1f}, {:.2f} s",
                  severity == 2 ? "hard" : severity == 1 ? "medium" : "light", contact.closing_speed,
                  contact.peak_intensity, contact.end - contact.start);
  if (contact.aggressor == ai) {
    if (severity == 2) {
      return Reply(time, ai, order, Emoji::kCollision, "Sorry, my bad!",
                   "AI hit the player, " + detail, true);
    }
    static constexpr std::array<std::string_view, 2> kOops = {"Oops!", "Didn't see you there."};
    return Reply(time, ai, order,
                 memory.replies % 2 ? Emoji::kSweatSmile : Emoji::kGrimacing,
                 Pick(kOops, memory.replies), "AI touched the player, " + detail);
  }
  if (contact.aggressor != 0 || severity == 0) {
    // A brush, or no one to blame.
    if (severity == 0 && contact.closing_speed < 0.5f && contact.aggressor != 0) {
      return std::nullopt;
    }
    static constexpr std::array<std::string_view, 2> kEasy = {"Easy there...", "Hey!"};
    return Reply(time, ai, order, Emoji::kUnamused, Pick(kEasy, memory.replies),
                 "contact, " + detail);
  }
  ++memory.grudge;
  memory.last_player_hit = time;
  if (severity == 2) {
    if (memory.grudge >= 3) {
      return Reply(time, ai, order, Emoji::kRage,
                   std::format("That's {} times now!", memory.grudge),
                   std::format("player rammed it again (grudge {}), {}", memory.grudge, detail),
                   true);
    }
    static constexpr std::array<std::string_view, 2> kHard = {"Seriously?!", "What was that?!"};
    return Reply(time, ai, order, Emoji::kCursing, Pick(kHard, memory.replies),
                 std::format("player rammed it (grudge {}), {}", memory.grudge, detail), true);
  }
  if (memory.grudge >= 2) {
    return Reply(time, ai, order, Emoji::kTriumph, "Again?!",
                 std::format("player hit it again (grudge {}), {}", memory.grudge, detail), true);
  }
  static constexpr std::array<std::string_view, 2> kWatch = {"Watch it!", "Mind the paint!"};
  return Reply(time, ai, order, Emoji::kAngry, Pick(kWatch, memory.replies),
               std::format("player hit it (grudge {}), {}", memory.grudge, detail));
}

std::optional<Reaction> Director::OnOvertake(const Overtake& overtake, const RaceOrder& order) {
  if (cars_.size() != order.car_count()) {
    Reset(order.car_count());
  }
  if (overtake.passer == 0 && overtake.passed > 0 && size_t(overtake.passed) < cars_.size()) {
    const int ai = overtake.passed;
    CarMemory& memory = cars_[ai];
    if (overtake.time - memory.last_player_hit <= options_.dirty_pass_window) {
      ++memory.grudge;
      return Reply(overtake.time, ai, order, Emoji::kRage, "Dirty pass!",
                   std::format("player passed it right after hitting it (grudge {})",
                               memory.grudge),
                   true);
    }
    if (memory.grudge > 0) {
      return Reply(overtake.time, ai, order, Emoji::kTriumph, "I'll get you back.",
                   std::format("player passed it (grudge {})", memory.grudge));
    }
    static constexpr std::array<std::string_view, 2> kClean = {"Nice move.", "Well driven."};
    return Reply(overtake.time, ai, order,
                 memory.replies % 2 ? Emoji::kClap : Emoji::kThumbsUp,
                 Pick(kClean, memory.replies), "player passed it cleanly");
  }
  if (overtake.passed == 0 && overtake.passer > 0 && size_t(overtake.passer) < cars_.size()) {
    const int ai = overtake.passer;
    if (cars_[ai].grudge > 0) {
      return Reply(overtake.time, ai, order, Emoji::kSmirk, "Payback!",
                   std::format("it passed the player (grudge {})", cars_[ai].grudge));
    }
    return Reply(overtake.time, ai, order, Emoji::kWave, "See ya!", "it passed the player");
  }
  return std::nullopt;
}

void Feed::Add(double now, const Reaction& reaction) {
  std::erase_if(lines_, [&](const Line& line) { return now - line.added >= options_.lifetime; });
  lines_.push_back({now, FeedLine{reaction.position, reaction.emoji, reaction.text, 1.0f}});
  while (lines_.size() > options_.max_lines) {
    lines_.erase(lines_.begin());
  }
}

std::vector<FeedLine> Feed::Visible(double now) const {
  std::vector<FeedLine> visible;
  for (const Line& line : lines_) {
    const double age = now - line.added;
    if (age < 0.0 || age >= options_.lifetime) {
      continue;
    }
    const double in = options_.fade_in > 0 ? std::min(1.0, age / options_.fade_in) : 1.0;
    const double out =
        options_.fade_out > 0 ? std::min(1.0, (options_.lifetime - age) / options_.fade_out) : 1.0;
    FeedLine copy = line.line;
    copy.alpha = float(std::clamp(std::min(in, out), 0.0, 1.0));
    visible.push_back(std::move(copy));
  }
  return visible;
}

bool Feed::Active(double now) const {
  return std::any_of(lines_.begin(), lines_.end(),
                     [&](const Line& line) { return now - line.added < options_.lifetime; });
}

}  // namespace fm4_static_recomp::aireactions
