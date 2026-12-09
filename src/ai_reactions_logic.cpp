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

uint32_t Seed(uint32_t seed) { return seed ? seed : std::random_device{}(); }

// What the drivers say: several ways of saying each thing, one picked at random.
constexpr std::string_view kSorry[] = {
    "Sorry, my bad!", "My fault, sorry!", "Whoops, that was me.", "Sorry! Misjudged that.",
    "Apologies!", "Ugh, sorry about that."};
constexpr std::string_view kOops[] = {
    "Oops!", "Didn't see you there.", "Sorry, tight squeeze.", "My bad.", "Whoops, close one.",
    "Just a tap, sorry!"};
constexpr std::string_view kEasy[] = {
    "Easy there...", "Hey!", "Careful!", "Bit close...", "Give me some room.", "Eyes up!"};
constexpr std::string_view kHard[] = {
    "Seriously?!", "What was that?!", "Are you kidding me?!", "You call that racing?!",
    "Unbelievable!", "That was on purpose!"};
constexpr std::string_view kCounted[] = {  // {} is how many times
    "That's {} times now!", "{} times?! Really?!", "Hit number {}. I'm counting.",
    "That's {} now. Enough!"};
constexpr std::string_view kAgain[] = {
    "Again?!", "Not again!", "You again?!", "Seriously, again?", "Stop doing that!"};
constexpr std::string_view kWatch[] = {
    "Watch it!", "Mind the paint!", "Watch the mirrors!", "Do you mind?", "Back off!",
    "Easy on the bumper!"};
constexpr std::string_view kDirty[] = {
    "Dirty pass!", "That's not racing!", "Cheap move!", "You punted me!", "Bump and run, huh?",
    "Stewards?!"};
constexpr std::string_view kGrudgePass[] = {
    "I'll get you back.", "This isn't over.", "I'll remember that.", "See you next corner...",
    "Enjoy it while it lasts."};
constexpr std::string_view kClean[] = {
    "Nice move.", "Well driven.", "Clean pass, respect.", "Good one!", "Fair play.",
    "Didn't see that coming!"};
constexpr std::string_view kPayback[] = {
    "Payback!", "How'd you like that?", "Told you I'd be back!", "Now we're even.",
    "Remember me?"};
constexpr std::string_view kSeeYa[] = {
    "See ya!", "Coming through!", "Bye bye!", "Later!", "Catch me if you can!"};
constexpr std::string_view kLaugh[] = {
    "Ouch!", "Nice wall.", "That'll buff out.", "Walls aren't brakes!", "Hope that's a rental.",
    "Need a map?"};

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

Director::Director(Options options) : options_(options), random_(Seed(options.seed)) {}

std::string Director::Pick(std::span<const std::string_view> texts) {
  if (texts.empty()) {
    return {};
  }
  const auto last = last_pick_.find(texts.data());
  size_t pick = std::uniform_int_distribution<size_t>(0, texts.size() - 1)(random_);
  if (last != last_pick_.end() && texts.size() > 1 && pick == last->second) {
    pick = (pick + 1 + std::uniform_int_distribution<size_t>(0, texts.size() - 2)(random_)) %
           texts.size();
  }
  last_pick_[texts.data()] = pick;
  return std::string(texts[pick]);
}

std::optional<Reaction> Director::Reply(double time, int car, const RaceOrder& order, Cause cause,
                                        Emoji emoji, std::string text, std::string why,
                                        bool priority) {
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
  reaction.cause = cause;
  reaction.priority = priority;
  reaction.grudge = memory.grudge;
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
    auto reply = Reply(time, nearest, order, Cause::kWallLaugh, Emoji::kJoy, Pick(kLaugh),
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
      return Reply(time, ai, order, Cause::kAiHitPlayer, Emoji::kCollision, Pick(kSorry),
                   "AI hit the player, " + detail, true);
    }
    return Reply(time, ai, order, Cause::kAiTouchedPlayer,
                 memory.replies % 2 ? Emoji::kSweatSmile : Emoji::kGrimacing,
                 Pick(kOops), "AI touched the player, " + detail);
  }
  if (contact.aggressor != 0 || severity == 0) {
    // A brush, or no one to blame.
    if (severity == 0 && contact.closing_speed < 0.5f && contact.aggressor != 0) {
      return std::nullopt;
    }
    return Reply(time, ai, order, Cause::kContact, Emoji::kUnamused, Pick(kEasy),
                 "contact, " + detail);
  }
  ++memory.grudge;
  memory.last_player_hit = time;
  if (severity == 2) {
    if (memory.grudge >= 3) {
      return Reply(time, ai, order, Cause::kPlayerRammed, Emoji::kRage,
                   std::vformat(Pick(kCounted), std::make_format_args(memory.grudge)),
                   std::format("player rammed it again (grudge {}), {}", memory.grudge, detail),
                   true);
    }
    return Reply(time, ai, order, Cause::kPlayerRammed, Emoji::kCursing, Pick(kHard),
                 std::format("player rammed it (grudge {}), {}", memory.grudge, detail), true);
  }
  if (memory.grudge >= 2) {
    return Reply(time, ai, order, Cause::kPlayerRammed, Emoji::kTriumph, Pick(kAgain),
                 std::format("player hit it again (grudge {}), {}", memory.grudge, detail), true);
  }
  return Reply(time, ai, order, Cause::kPlayerRammed, Emoji::kAngry, Pick(kWatch),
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
      return Reply(overtake.time, ai, order, Cause::kDirtyPass, Emoji::kRage, Pick(kDirty),
                   std::format("player passed it right after hitting it (grudge {})",
                               memory.grudge),
                   true);
    }
    if (memory.grudge > 0) {
      return Reply(overtake.time, ai, order, Cause::kGrudgePass, Emoji::kTriumph, Pick(kGrudgePass),
                   std::format("player passed it (grudge {})", memory.grudge));
    }
    return Reply(overtake.time, ai, order, Cause::kCleanPass,
                 memory.replies % 2 ? Emoji::kClap : Emoji::kThumbsUp,
                 Pick(kClean), "player passed it cleanly");
  }
  if (overtake.passed == 0 && overtake.passer > 0 && size_t(overtake.passer) < cars_.size()) {
    const int ai = overtake.passer;
    if (cars_[ai].grudge > 0) {
      return Reply(overtake.time, ai, order, Cause::kPayback, Emoji::kSmirk, Pick(kPayback),
                   std::format("it passed the player (grudge {})", cars_[ai].grudge));
    }
    return Reply(overtake.time, ai, order, Cause::kAiPassed, Emoji::kWave, Pick(kSeeYa),
                 "it passed the player");
  }
  return std::nullopt;
}

ShowGate::ShowGate(Options options) : options_(options), random_(Seed(options.seed)) {}

float ShowGate::Chance(double time, bool priority) {
  std::erase_if(shown_, [&](double shown) { return time - shown >= options_.window; });
  if (priority) {
    return options_.priority_chance;
  }
  return std::pow(options_.chance_after, float(shown_.size()));
}

bool ShowGate::Admit(double time, bool priority) {
  const float chance = Chance(time, priority);
  const bool shown =
      chance >= 1.0f || std::uniform_real_distribution<float>(0.0f, 1.0f)(random_) < chance;
  if (shown) {
    shown_.push_back(time);
  }
  return shown;
}

std::string DriverName(std::u16string_view raw) {
  std::string out;
  for (size_t i = 0; i < raw.size(); ++i) {
    uint32_t c = raw[i];
    if (c >= 0xD800 && c < 0xDC00 && i + 1 < raw.size() && raw[i + 1] >= 0xDC00 &&
        raw[i + 1] < 0xE000) {
      c = 0x10000 + ((c - 0xD800) << 10) + (raw[i + 1] - 0xDC00);
      ++i;
    } else if (c >= 0xD800 && c < 0xE000) {
      c = 0xFFFD;
    }
    if (c == 0) {
      break;
    }
    if (c < 0x80) {
      out += char(c);
    } else if (c < 0x800) {
      out += char(0xC0 | c >> 6);
      out += char(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
      out += char(0xE0 | c >> 12);
      out += char(0x80 | (c >> 6 & 0x3F));
      out += char(0x80 | (c & 0x3F));
    } else {
      out += char(0xF0 | c >> 18);
      out += char(0x80 | (c >> 12 & 0x3F));
      out += char(0x80 | (c >> 6 & 0x3F));
      out += char(0x80 | (c & 0x3F));
    }
  }
  constexpr std::string_view kAiMark = "(AI) ";
  if (out.starts_with(kAiMark)) {
    out.erase(0, kAiMark.size());
  }
  while (!out.empty() && out.back() == ' ') {
    out.pop_back();
  }
  return out;
}

std::string DriverLabel(const std::string& name, int position) {
  return name.empty() ? "P" + std::to_string(position) : name;
}

void Feed::Add(double now, const Reaction& reaction) {
  std::erase_if(lines_, [&](const Line& line) { return now - line.added >= options_.lifetime; });
  lines_.push_back(
      {now, FeedLine{reaction.position, reaction.name, reaction.emoji, reaction.text, 1.0f}});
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

namespace {
bool Close(float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; }
}  // namespace

std::optional<Camera> ParseCamera(const std::array<float, 20>& values) {
  for (const float value : values) {
    if (!std::isfinite(value) || std::fabs(value) > 1e6f) {
      return std::nullopt;
    }
  }
  Camera camera;
  std::copy_n(values.begin(), 16, camera.view.begin());
  const auto& m = camera.view;
  if (!Close(m[3], 0, 1e-4f) || !Close(m[7], 0, 1e-4f) || !Close(m[11], 0, 1e-4f) ||
      !Close(m[15], 1, 1e-4f)) {
    return std::nullopt;
  }
  // The 3x3 must be a rotation.
  for (int i = 0; i < 3; ++i) {
    const int j = (i + 1) % 3;
    const float length = m[4 * i] * m[4 * i] + m[4 * i + 1] * m[4 * i + 1] + m[4 * i + 2] * m[4 * i + 2];
    const float dot = m[4 * i] * m[4 * j] + m[4 * i + 1] * m[4 * j + 1] + m[4 * i + 2] * m[4 * j + 2];
    if (!Close(length, 1.0f, 0.01f) || std::fabs(dot) > 0.01f) {
      return std::nullopt;
    }
  }
  camera.fov_y_degrees = values[16];
  camera.aspect = values[17];
  camera.near_plane = values[18];
  camera.far_plane = values[19];
  if (camera.fov_y_degrees < 10.0f || camera.fov_y_degrees > 130.0f || camera.aspect < 0.5f ||
      camera.aspect > 4.0f || camera.near_plane <= 0.0f || camera.near_plane > 10.0f ||
      camera.far_plane < 50.0f || camera.far_plane <= camera.near_plane) {
    return std::nullopt;
  }
  return camera;
}

Vec3 CameraEye(const Camera& camera) {
  // view = [R 0; t 1] with t = -eye R, so eye = -t R^T.
  const auto& m = camera.view;
  const float tx = m[12], ty = m[13], tz = m[14];
  return {-(tx * m[0] + ty * m[1] + tz * m[2]), -(tx * m[4] + ty * m[5] + tz * m[6]),
          -(tx * m[8] + ty * m[9] + tz * m[10])};
}

std::optional<ScreenPoint> Project(const Camera& camera, const Vec3& p) {
  const auto& m = camera.view;
  const float x = p.x * m[0] + p.y * m[4] + p.z * m[8] + m[12];
  const float y = p.x * m[1] + p.y * m[5] + p.z * m[9] + m[13];
  const float z = p.x * m[2] + p.y * m[6] + p.z * m[10] + m[14];
  if (z < std::max(camera.near_plane, 0.05f)) {
    return std::nullopt;
  }
  const float tangent = std::tan(camera.fov_y_degrees * 0.5f * 3.14159265f / 180.0f);
  const float ndc_x = x / (z * tangent * camera.aspect);
  const float ndc_y = y / (z * tangent);
  return ScreenPoint{(ndc_x + 1.0f) * 0.5f, (1.0f - ndc_y) * 0.5f, z};
}

std::optional<Placement> PlaceOverCar(const Camera& camera, const Vec3& car,
                                      const PlaceOptions& options) {
  const auto point = Project(camera, Vec3{car.x, car.y + options.lift, car.z});
  if (!point || point->depth < options.min_depth || point->depth > options.max_depth ||
      point->x < -options.margin || point->x > 1.0f + options.margin ||
      point->y < -options.margin || point->y > 1.0f + options.margin) {
    return std::nullopt;
  }
  const float tangent = std::tan(camera.fov_y_degrees * 0.5f * 3.14159265f / 180.0f);
  const float size = options.world_size / (2.0f * point->depth * tangent);
  return Placement{point->x, point->y, std::clamp(size, options.min_size, options.max_size),
                   point->depth};
}

void Bubbles::Add(double now, const Reaction& reaction) {
  std::erase_if(bubbles_, [&](const auto& entry) {
    return now - entry.second.first >= options_.lifetime;
  });
  bubbles_[reaction.car] = {now, reaction.emoji};
}

std::vector<Bubble> Bubbles::Visible(double now) const {
  std::vector<Bubble> visible;
  for (const auto& [car, entry] : bubbles_) {
    const double age = now - entry.first;
    if (age < 0.0 || age >= options_.lifetime) {
      continue;
    }
    Bubble bubble{car, entry.second, 1.0f, 1.0f};
    const double in = options_.fade_in > 0 ? std::min(1.0, age / options_.fade_in) : 1.0;
    const double out =
        options_.fade_out > 0 ? std::min(1.0, (options_.lifetime - age) / options_.fade_out) : 1.0;
    bubble.alpha = float(std::clamp(std::min(in, out), 0.0, 1.0));
    if (options_.pop > 0 && age < options_.pop) {
      // From 0.6 up past 1 and back: a small overshoot.
      const double t = age / options_.pop;
      bubble.scale = float(0.6 + 0.4 * t + 0.25 * std::sin(t * 3.14159265));
    }
    visible.push_back(bubble);
  }
  return visible;
}

bool Bubbles::Active(double now) const {
  return std::any_of(bubbles_.begin(), bubbles_.end(), [&](const auto& entry) {
    return now - entry.second.first < options_.lifetime;
  });
}

std::string_view MoodName(Mood mood) {
  switch (mood) {
    case Mood::kNormal:
      return "normal";
    case Mood::kSorry:
      return "sorry";
    case Mood::kGivingRoom:
      return "giving room";
    case Mood::kFiredUp:
      return "fired up";
  }
  return "?";
}

DriveSettings SettingsFor(Mood mood) {
  DriveSettings settings;
  switch (mood) {
    case Mood::kNormal:
      break;
    case Mood::kSorry:
      settings.pace = 0.85f;
      settings.aggression = 0.0f;
      settings.clearance = 3.0f;
      break;
    case Mood::kGivingRoom:
      settings.aggression = 0.0f;
      settings.clearance = 3.0f;
      break;
    case Mood::kFiredUp:
      settings.aggression = 1.0f;
      settings.boost = true;
      break;
  }
  return settings;
}

void Moods::Reset(size_t car_count) { cars_.assign(car_count, State{}); }

void Moods::Set(int car, Mood mood, double from, double seconds) {
  if (car <= 0 || size_t(car) >= cars_.size()) {
    return;
  }
  State& state = cars_[size_t(car)];
  // A calmer mood does not cut a fired-up one short.
  if (state.mood == Mood::kFiredUp && state.until > from && mood != Mood::kFiredUp &&
      mood != Mood::kNormal) {
    return;
  }
  state = {mood, from + seconds};
}

void Moods::OnReaction(const Reaction& reaction) {
  const double t = reaction.time;
  switch (reaction.cause) {
    case Cause::kAiHitPlayer:
      Set(reaction.car, Mood::kSorry, t, options_.sorry_seconds);
      break;
    case Cause::kAiTouchedPlayer:
      Set(reaction.car, Mood::kSorry, t, options_.touch_seconds);
      break;
    case Cause::kCleanPass:
      Set(reaction.car, Mood::kGivingRoom, t, options_.room_seconds);
      break;
    case Cause::kDirtyPass:
      Set(reaction.car, Mood::kFiredUp, t, options_.fired_up_seconds);
      break;
    case Cause::kPlayerRammed:
      if (reaction.grudge >= options_.fired_up_grudge) {
        Set(reaction.car, Mood::kFiredUp, t, options_.fired_up_seconds);
      }
      break;
    case Cause::kPayback:
      // Even again: back to normal.
      Set(reaction.car, Mood::kNormal, t, 0.0);
      break;
    default:
      break;
  }
}

Mood Moods::Get(size_t car, double now) const {
  if (car >= cars_.size() || now >= cars_[car].until) {
    return Mood::kNormal;
  }
  return cars_[car].mood;
}

}  // namespace fm4_static_recomp::aireactions
