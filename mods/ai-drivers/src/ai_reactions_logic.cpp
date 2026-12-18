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
    {"1f937", "shrug"},
    {"1f630", "anxious"},
    {"1f64f", "pray"},
    {"1f6e1", "shield"},
    {"1f4fb", "radio"},
    {"1f60e", "cool"},
    {"1f91d", "handshake"},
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
constexpr std::string_view kIncident[] = {
    "Racing incident.", "That's racing.", "Nobody's fault.", "Rubbing's racing.",
    "Both of us, fair enough."};
constexpr std::string_view kFlare[] = {
    "You again...", "I haven't forgotten.", "Still owe you one.", "Here we go again.",
    "Oh, it's you."};
constexpr std::string_view kRivalHello[] = {
    "You again.", "Round two.", "Remember last time?", "Not you again...",
    "I've been waiting for this."};
constexpr std::string_view kRivalRevenge[] = {
    "Not this time.", "I've been practising.", "Revenge time.", "You got lucky last race.",
    "Today's my day."};
constexpr std::string_view kFocusLines[] = {
    "Not today.", "Bring it.", "Focus...", "You won't get by.", "Hold the line."};
constexpr std::string_view kFearLines[] = {
    "Too close!", "Back off, please!", "Easy, easy...", "Don't hit me!", "Gah, pressure!"};
constexpr std::string_view kBackDownLines[] = {
    "After you.", "Go on then.", "Take it.", "Not worth it.", "Fine, pass."};
constexpr std::string_view kLockInLines[] = {
    "Locking in.", "I'm coming for you.", "Got you in my sights.", "Here I come.",
    "Reeling you in."};
constexpr std::string_view kGiveBackLines[] = {
    "Thanks, respect.", "Fair play.", "Appreciated.", "That's how it's done.", "Classy. Thanks."};
constexpr std::string_view kNoGiveBackLines[] = {
    "Keeping it, huh?", "Not giving it back? Noted.", "So that's how it is.",
    "You owe me one.", "Unbelievable."};
constexpr std::string_view kBlueYieldLines[] = {
    "Go ahead.", "Blue flag, all yours.", "Through you go.", "Lapping me? Fine.", "After you."};
constexpr std::string_view kBlueHoldLines[] = {
    "Make me.", "Blue flag? Never heard of it.", "Earn it.", "I'm racing too!", "Not so fast."};
constexpr std::string_view kDefendLines[] = {
    "Door's shut.", "Not through here.", "Covering the inside.", "Nice try.", "Mine."};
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

namespace {

// Each temperament's own words for some replies.
struct TemperamentLines {
  Temperament temperament;
  Cause cause;
  std::span<const std::string_view> lines;
};
constexpr std::string_view kHotRammed[] = {"Oi! Watch it!", "You want a fight?!",
                                           "Do that again. I dare you."};
constexpr std::string_view kHotContact[] = {"Get off me!", "Move over!", "Back off!"};
constexpr std::string_view kHotPassed[] = {"Eat my dust!", "Too slow!", "Later, loser!"};
constexpr std::string_view kHotClean[] = {"Lucky.", "Enjoy it, it won't last.", "Hmph."};
constexpr std::string_view kHotHit[] = {"Should've moved!", "You were in my way!",
                                        "That's racing!"};
constexpr std::string_view kHotLaugh[] = {"HA! Nice one!", "Ha! Wall wins!"};
constexpr std::string_view kHotFlare[] = {"YOU. Again.", "Round two!", "Remember me, punk?"};
constexpr std::string_view kGentRammed[] = {"Steady on!", "I say, careful!",
                                            "A bit much, that."};
constexpr std::string_view kGentContact[] = {"Pardon me.", "Close quarters!",
                                             "Mind yourself."};
constexpr std::string_view kGentPassed[] = {"Excuse me.", "Pardon, coming by.",
                                            "After you... no, after me."};
constexpr std::string_view kGentClean[] = {"Beautifully done.", "Well raced.", "Textbook."};
constexpr std::string_view kGentHit[] = {"Terribly sorry!", "My apologies!",
                                         "Entirely my fault."};
constexpr std::string_view kGentLaugh[] = {"Oh dear.", "Are you all right?"};
constexpr std::string_view kGentIncident[] = {"No harm done.", "Fair racing, that."};
constexpr std::string_view kRookRammed[] = {"Hey! Not fair!", "Whoa! Careful!", "Ahh! Don't!"};
constexpr std::string_view kRookContact[] = {"Eek!", "Too close!", "Sorry? Sorry!"};
constexpr std::string_view kRookPassed[] = {"I passed someone!", "Did I just...?", "Woo!"};
constexpr std::string_view kRookClean[] = {"Whoa, how?", "Teach me that!", "Wow."};
constexpr std::string_view kRookHit[] = {"SO sorry!", "Where are the brakes?!",
                                         "Oh no, oh no..."};
constexpr std::string_view kRookLaugh[] = {"Yikes!", "Ooh, that looked bad."};
constexpr std::string_view kVetRammed[] = {"Seen it before.", "Rookie move.", "Noted."};
constexpr std::string_view kVetContact[] = {"Easy.", "Hold your line.", "Patience."};
constexpr std::string_view kVetPassed[] = {"Experience, kid.", "Take notes.",
                                           "Inside line, every time."};
constexpr std::string_view kVetClean[] = {"Good. Clean.", "Fair enough.", "You'll go far."};
constexpr std::string_view kVetHit[] = {"My mistake.", "Misjudged it. Sorry.",
                                        "On me, that one."};
constexpr std::string_view kVetLaugh[] = {"Classic.", "Brake earlier next time."};
constexpr std::string_view kSulkRammed[] = {"Typical.", "Of course you did.",
                                            "I'll remember that."};
constexpr std::string_view kSulkContact[] = {"Ugh.", "Great. Just great.", "Whatever."};
constexpr std::string_view kSulkPassed[] = {"Finally.", "About time.", "Hmph. Bye."};
constexpr std::string_view kSulkClean[] = {"Whatever.", "Fine. Go.", "Didn't want it anyway."};
constexpr std::string_view kSulkHit[] = {"...Sorry, I guess.", "Wasn't my fault. Mostly.",
                                         "Fine, sorry."};
constexpr std::string_view kSulkLaugh[] = {"Serves you right.", "Karma."};
constexpr std::string_view kSulkFlare[] = {"Still mad about earlier.", "Don't think I forgot.",
                                           "You. Hmph."};

const TemperamentLines kTemperamentLines[] = {
    {Temperament::kHothead, Cause::kPlayerRammed, kHotRammed},
    {Temperament::kHothead, Cause::kContact, kHotContact},
    {Temperament::kHothead, Cause::kAiPassed, kHotPassed},
    {Temperament::kHothead, Cause::kCleanPass, kHotClean},
    {Temperament::kHothead, Cause::kAiHitPlayer, kHotHit},
    {Temperament::kHothead, Cause::kAiTouchedPlayer, kHotHit},
    {Temperament::kHothead, Cause::kWallLaugh, kHotLaugh},
    {Temperament::kHothead, Cause::kFlareUp, kHotFlare},
    {Temperament::kGentleman, Cause::kPlayerRammed, kGentRammed},
    {Temperament::kGentleman, Cause::kContact, kGentContact},
    {Temperament::kGentleman, Cause::kAiPassed, kGentPassed},
    {Temperament::kGentleman, Cause::kCleanPass, kGentClean},
    {Temperament::kGentleman, Cause::kAiHitPlayer, kGentHit},
    {Temperament::kGentleman, Cause::kAiTouchedPlayer, kGentHit},
    {Temperament::kGentleman, Cause::kWallLaugh, kGentLaugh},
    {Temperament::kGentleman, Cause::kRacingIncident, kGentIncident},
    {Temperament::kRookie, Cause::kPlayerRammed, kRookRammed},
    {Temperament::kRookie, Cause::kContact, kRookContact},
    {Temperament::kRookie, Cause::kAiPassed, kRookPassed},
    {Temperament::kRookie, Cause::kCleanPass, kRookClean},
    {Temperament::kRookie, Cause::kAiHitPlayer, kRookHit},
    {Temperament::kRookie, Cause::kAiTouchedPlayer, kRookHit},
    {Temperament::kRookie, Cause::kWallLaugh, kRookLaugh},
    {Temperament::kVeteran, Cause::kPlayerRammed, kVetRammed},
    {Temperament::kVeteran, Cause::kContact, kVetContact},
    {Temperament::kVeteran, Cause::kAiPassed, kVetPassed},
    {Temperament::kVeteran, Cause::kCleanPass, kVetClean},
    {Temperament::kVeteran, Cause::kAiHitPlayer, kVetHit},
    {Temperament::kVeteran, Cause::kAiTouchedPlayer, kVetHit},
    {Temperament::kVeteran, Cause::kWallLaugh, kVetLaugh},
    {Temperament::kSulker, Cause::kPlayerRammed, kSulkRammed},
    {Temperament::kSulker, Cause::kContact, kSulkContact},
    {Temperament::kSulker, Cause::kAiPassed, kSulkPassed},
    {Temperament::kSulker, Cause::kCleanPass, kSulkClean},
    {Temperament::kSulker, Cause::kAiHitPlayer, kSulkHit},
    {Temperament::kSulker, Cause::kAiTouchedPlayer, kSulkHit},
    {Temperament::kSulker, Cause::kWallLaugh, kSulkLaugh},
    {Temperament::kSulker, Cause::kFlareUp, kSulkFlare},
};

}  // namespace

std::string_view TemperamentName(Temperament temperament) {
  switch (temperament) {
    case Temperament::kHothead:
      return "hothead";
    case Temperament::kGentleman:
      return "gentleman";
    case Temperament::kRookie:
      return "rookie";
    case Temperament::kVeteran:
      return "veteran";
    case Temperament::kSulker:
      return "sulker";
    default:
      return "?";
  }
}

Personality PersonalityOf(Temperament temperament) {
  Personality p;
  p.temperament = temperament;
  p.plain = false;
  switch (temperament) {
    case Temperament::kHothead:
      p.grudge_gain = 1.5f;
      p.grudge_fade_seconds = 90;
      p.respect_gain = 0.5f;
      p.confidence = 0.8f;
      p.mood_length = 1.3f;
      p.fired_up_grudge = 1;
      p.apologises = false;
      p.flares = true;
      break;
    case Temperament::kGentleman:
      p.grudge_gain = 0.6f;
      p.grudge_fade_seconds = 30;
      p.respect_gain = 1.5f;
      p.confidence = 0.6f;
      p.mood_length = 0.8f;
      p.fired_up_grudge = 3;
      break;
    case Temperament::kRookie:
      p.grudge_gain = 1.0f;
      p.grudge_fade_seconds = 45;
      p.respect_gain = 1.2f;
      p.confidence = 0.25f;
      p.mood_length = 1.2f;
      p.fired_up_grudge = 3;
      break;
    case Temperament::kVeteran:
      p.grudge_gain = 0.8f;
      p.grudge_fade_seconds = 40;
      p.respect_gain = 1.0f;
      p.confidence = 0.9f;
      p.mood_length = 0.6f;
      p.fired_up_grudge = 2;
      break;
    case Temperament::kSulker:
      p.grudge_gain = 1.2f;
      p.grudge_fade_seconds = 180;
      p.respect_gain = 0.7f;
      p.confidence = 0.5f;
      p.mood_length = 1.6f;
      p.fired_up_grudge = 2;
      p.flares = true;
      break;
    default:
      break;
  }
  return p;
}

Personality PersonalityFor(std::string_view name) {
  // FNV-1a: stable across runs and platforms.
  uint32_t hash = 2166136261u;
  for (const char c : name) {
    hash = (hash ^ uint8_t(c)) * 16777619u;
  }
  Personality p = PersonalityOf(Temperament(hash % uint32_t(Temperament::kCount)));
  // A little of their own within the temperament.
  const float jitter = float((hash >> 8) % 21) / 100.0f - 0.10f;  // -0.10 to +0.10
  p.confidence = std::clamp(p.confidence + jitter, 0.05f, 0.95f);
  return p;
}

float SharedBlame(const CarState& car_a, const CarState& car_b) {
  Vec3 line = Sub(car_b.position, car_a.position);
  const float length = Length(line);
  if (length < 1e-3f) {
    return 0.0f;
  }
  const Vec3 dir{line.x / length, line.y / length, line.z / length};
  const float into_b = Dot(car_a.velocity, dir);
  const float into_a = -Dot(car_b.velocity, dir);
  const float high = std::max(into_a, into_b);
  const float low = std::min(into_a, into_b);
  return high > 0.0f && low > 0.0f ? low / high : 0.0f;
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
    contact.shared = sample.shared;
  }
  contact.end = std::max(contact.end, sample.time);
  contact.peak_intensity = std::max(contact.peak_intensity, sample.intensity);
  if (sample.closing_speed > contact.closing_speed) {
    contact.closing_speed = sample.closing_speed;
    contact.aggressor = sample.aggressor;
    contact.shared = sample.shared;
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
                                        bool priority, std::string_view situation, int count) {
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
  reaction.grudge = int(std::lround(FadedGrudge(memory, time)));
  reaction.emoji = emoji;
  reaction.text = std::move(text);
  reaction.why = std::move(why);
  reaction.rival = memory.race_rival || memory.rival;
  if (lines_) {
    const std::string_view key = situation.empty() ? SituationFor(cause) : situation;
    if (!key.empty()) {
      if (auto line = lines_(key, memory.personality, reaction.rival, count)) {
        reaction.emoji_code = std::move(line->emoji);
        reaction.text = std::move(line->text);
        reaction.why += std::format(" [{}]", key);
      }
    }
  }
  return reaction;
}

std::string_view Reaction::EmojiCode() const {
  return emoji_code.empty() ? EmojiCodePoint(emoji) : std::string_view(emoji_code);
}

std::string_view SituationFor(Cause cause) {
  switch (cause) {
    case Cause::kContact: return "contact";
    case Cause::kPlayerRammed: return "rammed";
    case Cause::kAiTouchedPlayer: return "touched";
    case Cause::kAiHitPlayer: return "hit";
    case Cause::kCleanPass: return "pass.clean";
    case Cause::kDirtyPass: return "pass.dirty";
    case Cause::kGrudgePass: return "pass.grudge";
    case Cause::kAiPassed: return "passed";
    case Cause::kPayback: return "payback";
    case Cause::kWallLaugh: return "wall";
    case Cause::kRacingIncident: return "incident";
    case Cause::kFlareUp: return "flare";
    case Cause::kRivalGreeting: return "start.rival";
    case Cause::kFocus: return "focus";
    case Cause::kFear: return "fear";
    case Cause::kBackDown: return "backdown";
    case Cause::kLockIn: return "lockin";
    case Cause::kGiveBack: return "giveback";
    case Cause::kNoGiveBack: return "nogiveback";
    case Cause::kBlueYield: return "blue.yield";
    case Cause::kBlueHold: return "blue.hold";
    case Cause::kDefend: return "defend";
    case Cause::kFairFight: return "fairfight";
    case Cause::kShakeItOff: return "shake";
    case Cause::kComingForYou: return "charge";
    case Cause::kLetBy: return "letby";
    case Cause::kStressed: return "stress";
    case Cause::kLearned: return "learn";
    case Cause::kFriendCompliment: return "friend.compliment";
    case Cause::kFriendLetBy: return "friend.letby";
    default: return {};  // the field, the radio and gestures name their own
  }
}

bool Warm(Cause cause) {
  switch (cause) {
    case Cause::kCleanPass:
    case Cause::kFriendCompliment:
    case Cause::kFriendLetBy:
    case Cause::kGiveBack:
    case Cause::kFairFight:
    case Cause::kBlueYield:
    case Cause::kLetBy:
      return true;
    default:
      return false;
  }
}

bool Pressure(Cause cause) {
  switch (cause) {
    case Cause::kFocus:
    case Cause::kFear:
    case Cause::kBackDown:
    case Cause::kDefend:
    case Cause::kBlueHold:
    case Cause::kStressed:
      return true;
    default:
      return false;
  }
}

// Contact (ramming, hits, a dirty pass) is not here: that is always answered.
bool Sour(Cause cause) {
  switch (cause) {
    case Cause::kGrudgePass:
    case Cause::kPayback:
    case Cause::kFlareUp:
    case Cause::kWallLaugh:
    case Cause::kNoGiveBack:
    case Cause::kLockIn:
    case Cause::kComingForYou:
      return true;
    default:
      return Pressure(cause);
  }
}

bool IdleTalk(Cause cause, bool to_player) {
  switch (cause) {
    case Cause::kRadio:
    case Cause::kGesture:
    case Cause::kShakeItOff:
    case Cause::kLearned:
    case Cause::kMistake:
    case Cause::kFieldHit:
    case Cause::kFieldPayback:
    case Cause::kFlareUp:
      return true;
    default:
      return !to_player;
  }
}

const Personality Director::kPlain{};

void Director::SetPersonality(size_t car, const Personality& personality) {
  if (car < cars_.size()) {
    cars_[car].personality = personality;
  }
}

const Personality& Director::PersonalityOfCar(size_t car) const {
  return car < cars_.size() ? cars_[car].personality : kPlain;
}

float Director::FadedGrudge(const CarMemory& memory, double time) const {
  if (memory.grudge <= 0.0f) {
    return 0.0f;
  }
  const double fade = std::max(1.0, memory.personality.grudge_fade_seconds);
  const double faded = std::floor(std::max(0.0, time - memory.last_wrong) / fade);
  return std::max(0.0f, memory.grudge - float(faded));
}

void Director::Remember(size_t car, double time, float grudge, float respect, float rivalry,
                        bool rival, bool beaten_last) {
  if (car == 0 || car >= cars_.size()) {
    return;
  }
  CarMemory& memory = cars_[car];
  memory.grudge = std::max(0.0f, grudge);
  memory.last_wrong = time;
  memory.respect = std::max(0.0f, respect);
  memory.rivalry = rivalry;
  memory.rival = rival;
  memory.beaten_last = beaten_last;
}

std::optional<Reaction> Director::OnStart(double time, const RaceOrder& order) {
  if (cars_.size() != order.car_count()) {
    return std::nullopt;
  }
  int fiercest = -1;
  for (size_t i = 1; i < cars_.size(); ++i) {
    if (cars_[i].rival && (fiercest < 0 || cars_[i].rivalry > cars_[size_t(fiercest)].rivalry)) {
      fiercest = int(i);
    }
  }
  if (fiercest < 0) {
    return std::nullopt;
  }
  const CarMemory& memory = cars_[size_t(fiercest)];
  const bool revenge = memory.beaten_last;
  return Reply(time, fiercest, order, Cause::kRivalGreeting,
               revenge ? Emoji::kSmirk : Emoji::kTriumph,
               Pick(revenge ? std::span<const std::string_view>(kRivalRevenge)
                            : std::span<const std::string_view>(kRivalHello)),
               std::format("a rival (rivalry {:.1f}){}", memory.rivalry,
                           revenge ? ", beaten by the player last race" : ""),
               false, revenge ? "start.revenge" : "start.rival");
}

std::optional<Reaction> Director::OnNerve(double time, int car, Cause cause,
                                          const RaceOrder& order) {
  if (car <= 0 || size_t(car) >= cars_.size()) {
    return std::nullopt;
  }
  const CarMemory& memory = cars_[size_t(car)];
  switch (cause) {
    case Cause::kFocus:
      return Reply(time, car, order, cause, Emoji::kCool, Say(memory, cause, kFocusLines),
                   "focused under the player's pressure");
    case Cause::kFear:
      return Reply(time, car, order, cause, Emoji::kAnxious, Say(memory, cause, kFearLines),
                   "rattled by the player's pressure");
    case Cause::kBackDown:
      return Reply(time, car, order, cause, Emoji::kPray, Say(memory, cause, kBackDownLines),
                   "backing down under the player's pressure");
    case Cause::kLetBy:
      return Reply(time, car, order, cause, Emoji::kPray, Say(memory, cause, kBackDownLines),
                   "moving over to let the player by");
    case Cause::kLockIn:
      return Reply(time, car, order, cause, Emoji::kCool, Say(memory, cause, kLockInLines),
                   "locked in, chasing the player");
    default:
      return std::nullopt;
  }
}

std::optional<Reaction> Director::OnFairFight(double time, int car, const RaceOrder& order) {
  if (car <= 0 || size_t(car) >= cars_.size()) {
    return std::nullopt;
  }
  CarMemory& memory = cars_[size_t(car)];
  memory.respect += memory.personality.respect_gain;
  conduct_.push_back({time, car, Conduct::kFairFight});
  constexpr std::string_view kLines[] = {"Good fight.", "Great racing!", "That was fun.",
                                         "Hard but fair. Respect.", "Proper racing, that."};
  return Reply(time, car, order, Cause::kFairFight, Emoji::kHandshake, Pick(kLines),
               std::format("a long, clean fight with the player (respect {:.1f})",
                           memory.respect));
}

std::optional<Reaction> Director::OnCraft(double time, int car, Cause cause,
                                          const RaceOrder& order) {
  if (car <= 0 || size_t(car) >= cars_.size()) {
    return std::nullopt;
  }
  switch (cause) {
    case Cause::kBlueYield:
      return Reply(time, car, order, cause, Emoji::kThumbsUp, Pick(kBlueYieldLines),
                   "blue flag: lets the player lap it");
    case Cause::kBlueHold:
      return Reply(time, car, order, cause, Emoji::kSmirk, Pick(kBlueHoldLines),
                   "blue flag: holds the line against the player");
    case Cause::kDefend:
      return Reply(time, car, order, cause, Emoji::kShield, Pick(kDefendLines),
                   "defending against the player", true);
    default:
      return std::nullopt;
  }
}

float Director::GrudgeValue(size_t car, double time) const {
  return car < cars_.size() ? FadedGrudge(cars_[car], time) : 0.0f;
}

void Director::Wrong(CarMemory& memory, double time, float amount) {
  ++memory.wrongs;
  memory.grudge = FadedGrudge(memory, time) + amount * memory.personality.grudge_gain;
  memory.last_wrong = time;
}

int Director::Grudge(size_t car) const {
  return car < cars_.size() ? int(std::lround(cars_[car].grudge)) : 0;
}

int Director::GrudgeAt(size_t car, double time) const {
  return car < cars_.size() ? int(std::lround(FadedGrudge(cars_[car], time))) : 0;
}

std::string Director::Say(const CarMemory& memory, Cause cause,
                          std::span<const std::string_view> texts) {
  if (!memory.personality.plain &&
      std::uniform_real_distribution<float>(0.0f, 1.0f)(random_) < 0.7f) {
    for (const TemperamentLines& entry : kTemperamentLines) {
      if (entry.temperament == memory.personality.temperament && entry.cause == cause) {
        return Pick(entry.lines);
      }
    }
  }
  return Pick(texts);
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
    auto reply = Reply(time, nearest, order, Cause::kWallLaugh, Emoji::kJoy,
                       Say(cars_[nearest], Cause::kWallLaugh, kLaugh),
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
      std::format("{}, closing {:.1f} m/s, peak {:.1f}, {:.2f} s, shared {:.2f}",
                  severity == 2 ? "hard" : severity == 1 ? "medium" : "light", contact.closing_speed,
                  contact.peak_intensity, contact.end - contact.start, contact.shared);
  if (severity >= 1 && contact.shared >= options_.incident_share) {
    // Both drove into it: no one's fault, no grudge.
    return Reply(time, ai, order, Cause::kRacingIncident, Emoji::kShrug,
                 Say(memory, Cause::kRacingIncident, kIncident), "racing incident, " + detail);
  }
  if (contact.aggressor == ai) {
    if (severity == 2) {
      return Reply(time, ai, order, Cause::kAiHitPlayer, Emoji::kCollision,
                   Say(memory, Cause::kAiHitPlayer, kSorry), "AI hit the player, " + detail, true);
    }
    return Reply(time, ai, order, Cause::kAiTouchedPlayer,
                 memory.replies % 2 ? Emoji::kSweatSmile : Emoji::kGrimacing,
                 Say(memory, Cause::kAiTouchedPlayer, kOops), "AI touched the player, " + detail);
  }
  if (contact.aggressor != 0 || severity == 0) {
    // A brush, or no one to blame.
    if (severity == 0 && contact.closing_speed < 0.5f && contact.aggressor != 0) {
      return std::nullopt;
    }
    return Reply(time, ai, order, Cause::kContact, Emoji::kUnamused,
                 Say(memory, Cause::kContact, kEasy), "contact, " + detail);
  }
  ++memory.hits;
  Wrong(memory, time);
  memory.last_player_hit = time;
  conduct_.push_back(
      {time, ai, severity == 2 ? Conduct::kHardRam : Conduct::kRam, contact.closing_speed});
  const int grudge = int(std::lround(memory.grudge));
  if (severity == 2) {
    if (memory.hits >= 3) {
      return Reply(time, ai, order, Cause::kPlayerRammed, Emoji::kRage,
                   std::vformat(Pick(kCounted), std::make_format_args(memory.hits)),
                   std::format("player rammed it again (hit {}, grudge {}), {}", memory.hits,
                               grudge, detail),
                   true, "rammed.count", memory.hits);
    }
    return Reply(time, ai, order, Cause::kPlayerRammed, Emoji::kCursing, Pick(kHard),
                 std::format("player rammed it (hit {}, grudge {}), {}", memory.hits, grudge,
                             detail),
                 true, "rammed.hard");
  }
  if (memory.hits >= 2) {
    return Reply(time, ai, order, Cause::kPlayerRammed, Emoji::kTriumph, Pick(kAgain),
                 std::format("player hit it again (hit {}, grudge {}), {}", memory.hits, grudge,
                             detail),
                 true, "rammed.again");
  }
  return Reply(time, ai, order, Cause::kPlayerRammed, Emoji::kAngry,
               Say(memory, Cause::kPlayerRammed, kWatch),
               std::format("player hit it (hit {}, grudge {}), {}", memory.hits, grudge, detail));
}

std::optional<Reaction> Director::OnOvertake(const Overtake& overtake, const RaceOrder& order) {
  if (cars_.size() != order.car_count()) {
    Reset(order.car_count());
  }
  const double time = overtake.time;
  if (overtake.passer == 0 && overtake.passed > 0 && size_t(overtake.passed) < cars_.size()) {
    const int ai = overtake.passed;
    CarMemory& memory = cars_[ai];
    if (time - memory.last_player_hit <= options_.dirty_pass_window) {
      Wrong(memory, time);
      memory.owed = true;
      memory.give_back_until = time + options_.give_back_seconds;
      conduct_.push_back({time, ai, Conduct::kDirtyPass});
      return Reply(time, ai, order, Cause::kDirtyPass, Emoji::kRage, Pick(kDirty),
                   std::format("player passed it right after hitting it (grudge {})",
                               int(std::lround(memory.grudge))),
                   true);
    }
    const int grudge = GrudgeAt(size_t(ai), time);
    if (grudge > 0) {
      return Reply(time, ai, order, Cause::kGrudgePass, Emoji::kTriumph, Pick(kGrudgePass),
                   std::format("player passed it (grudge {})", grudge));
    }
    memory.respect += memory.personality.respect_gain;
    conduct_.push_back({time, ai, Conduct::kCleanPass});
    return Reply(time, ai, order, Cause::kCleanPass,
                 memory.replies % 2 ? Emoji::kClap : Emoji::kThumbsUp,
                 Say(memory, Cause::kCleanPass, kClean),
                 std::format("player passed it cleanly (respect {:.1f})", memory.respect));
  }
  if (overtake.passed == 0 && overtake.passer > 0 && size_t(overtake.passer) < cars_.size()) {
    const int ai = overtake.passer;
    CarMemory& memory = cars_[ai];
    if (memory.owed && time <= memory.give_back_until) {
      // The place given back: the grudge for it is gone.
      memory.owed = false;
      memory.grudge = 0;
      memory.respect += memory.personality.respect_gain * 2.0f;
      conduct_.push_back({time, ai, Conduct::kGiveBack});
      return Reply(time, ai, order, Cause::kGiveBack, Emoji::kHandshake, Pick(kGiveBackLines),
                   std::format("player gave the place back (respect {:.1f})", memory.respect),
                   true);
    }
    memory.owed = false;
    const int grudge = GrudgeAt(size_t(ai), time);
    if (grudge > 0) {
      return Reply(time, ai, order, Cause::kPayback, Emoji::kSmirk, Pick(kPayback),
                   std::format("it passed the player (grudge {})", grudge));
    }
    return Reply(time, ai, order, Cause::kAiPassed, Emoji::kWave,
                 Say(memory, Cause::kAiPassed, kSeeYa), "it passed the player");
  }
  return std::nullopt;
}

std::optional<Reaction> Director::OnNear(double time, const RaceOrder& order,
                                         const std::vector<CarState>& cars) {
  if (cars_.size() != order.car_count()) {
    Reset(order.car_count());
  }
  std::optional<Reaction> reply;
  for (size_t i = 1; i < cars.size() && i < cars_.size(); ++i) {
    CarMemory& memory = cars_[i];
    if (memory.owed && time > memory.give_back_until) {
      // Not given back: the grudge grows.
      memory.owed = false;
      Wrong(memory, time);
      if (!reply) {
        reply = Reply(time, int(i), order, Cause::kNoGiveBack, Emoji::kAngry,
                      Pick(kNoGiveBackLines),
                      std::format("player kept a place taken by contact (grudge {})",
                                  GrudgeAt(i, time)),
                      true);
      }
      continue;
    }
    const float distance = Distance(cars[i], cars[0]);
    const bool was_near = memory.close_by;
    if (distance <= options_.flare_near) {
      memory.close_by = true;
    } else if (distance >= options_.flare_far) {
      memory.close_by = false;
    }
    if (reply || was_near || !memory.close_by || !(memory.personality.flares || memory.rival) ||
        time - memory.last_flare < options_.flare_gap ||
        time - memory.last_player_hit < options_.flare_gap) {
      continue;
    }
    const int grudge = GrudgeAt(i, time);
    if (grudge <= 0) {
      continue;
    }
    reply = Reply(time, int(i), order, Cause::kFlareUp, Emoji::kUnamused,
                  Say(memory, Cause::kFlareUp, kFlare),
                  std::format("the player is near again ({:.0f} m), grudge {}", distance, grudge));
    if (reply) {
      memory.last_flare = time;
    }
  }
  return reply;
}

ShowGate::ShowGate(Options options) : options_(options), random_(Seed(options.seed)) {}

float ShowGate::Chance(double time, bool priority, bool facing, bool urgent) {
  std::erase_if(shown_, [&](double shown) { return time - shown >= options_.window; });
  if (urgent) {
    return 1.0f;
  }
  if (facing && time - last_facing_ < options_.spacing) {
    return 0.0f;
  }
  if (priority) {
    return options_.priority_chance;
  }
  return std::pow(options_.chance_after, float(shown_.size()));
}

bool ShowGate::Admit(double time, bool priority, bool facing, bool urgent) {
  const float chance = Chance(time, priority, facing, urgent);
  const bool shown = chance > 0.0f && (chance >= 1.0f ||
                                       std::uniform_real_distribution<float>(0.0f, 1.0f)(random_) <
                                           chance);
  if (shown) {
    shown_.push_back(time);
    if (facing || urgent) {
      last_facing_ = time;
    }
  }
  return shown;
}

bool UrgentForPlayer(const Reaction& reaction) {
  switch (reaction.cause) {
    case Cause::kPlayerRammed:
    case Cause::kAiTouchedPlayer:
    case Cause::kAiHitPlayer:
    case Cause::kDirtyPass:
    case Cause::kWallLaugh:
    case Cause::kComingForYou:  // the player should know who is coming
    case Cause::kLockIn:
      return true;
    case Cause::kContact:
    case Cause::kRacingIncident:
      return reaction.to_player;
    default:
      return false;
  }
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

std::string DebugRow(const DebugCar& car) {
  std::string row = std::format("P{:<2} #{:<2} {:<14.14} {:<9.9} c{:.2f}", car.position, car.car,
                                car.name.empty() ? "?" : car.name, car.temperament,
                                car.confidence);
  row += std::format(" | {:<9.9} {:<12.12} {:<12.12}", car.mood, car.nerve, car.craft);
  row += std::format(" | fat {:.2f}{}", car.fatigue, car.sloppy ? "!" : " ");
  row += std::format(" | grd {} rsp {:.1f}{}{}{}{}", car.grudge, car.respect,
                     car.rival ? " RIVAL" : "", car.race_rival ? " R!" : "",
                     car.race_friend ? " FRIEND" : "",
                     car.improved ? " +imp" : "");
  row += std::format(" | str {:.2f}{}{}{}", car.stress, car.boosted ? " shook" : "",
                     car.charging ? " CHARGE" : "",
                     car.band != 1.0f ? std::format(" band {:.2f}", car.band) : std::string());
  row += std::format(" | pace {:.2f} agg {} clr {} trq {:.2f}{}", car.pace,
                     car.aggression ? std::format("{:.2f}", *car.aggression) : "-",
                     car.clearance ? std::format("{:.1f}", *car.clearance) : "-", car.torque,
                     car.pack ? " pack" : "");
  if (car.skill > 0) {
    row += std::format(" | skl {:.2f} car trq {:.2f} held {}", car.skill, car.live_torque,
                       car.resets);
  }
  if (car.pressed_by >= 0) {
    row += std::format(" | pressed by #{}{} {:.1f}s", car.pressed_by,
                       car.alongside ? " beside" : "", car.pressed_seconds);
  }
  if (car.chasing >= 0) {
    row += std::format(" | chasing #{}", car.chasing);
  }
  row += std::format(" | {:.0f} m", car.distance);
  return row;
}

std::string DebugTag(const DebugCar& car) {
  std::string tag = std::format("P{} {}", car.position, car.temperament);
  if (car.mood != "normal") {
    tag += " " + car.mood;
  }
  if (car.nerve != "steady") {
    tag += " " + car.nerve;
  }
  if (car.craft != "racing") {
    tag += " " + car.craft;
  }
  tag += std::format(" f{:.1f}", car.fatigue);
  if (car.sloppy) {
    tag += " SLOPPY";
  }
  if (car.grudge > 0) {
    tag += std::format(" g{}", car.grudge);
  }
  if (car.rival || car.race_rival) {
    tag += " RIVAL";
  }
  if (car.race_friend) {
    tag += " FRIEND";
  }
  if (car.stress >= 0.4f) {
    tag += std::format(" s{:.1f}", car.stress);
  }
  if (car.charging) {
    tag += " CHARGE";
  }
  if (car.torque != 1.0f) {
    tag += std::format(" t{:.1f}", car.torque);
  }
  if (std::fabs(car.steer_offset) >= 0.1f) {
    tag += std::format(" {}{:.1f}m", car.steer_offset > 0 ? "<" : ">", std::fabs(car.steer_offset));
  }
  return tag;
}

std::string DriverLabel(const std::string& name, int position) {
  return name.empty() ? "P" + std::to_string(position) : name;
}

uint32_t FallbackColor(std::string_view name, int car) {
  static constexpr uint32_t kPalette[] = {
      0xE6194B, 0x3CB44B, 0xFFE119, 0x4363D8, 0xF58231, 0x911EB4, 0x42D4F4, 0xF032E6,
      0xBFEF45, 0xFABED4, 0x469990, 0xDCBEFF, 0x9A6324, 0xFFFAC8, 0x800000, 0xAAFFC3,
  };
  uint32_t hash = 2166136261u;
  if (name.empty()) {
    hash ^= uint32_t(car);
    hash *= 16777619u;
  }
  for (const char c : name) {
    hash ^= uint8_t(c);
    hash *= 16777619u;
  }
  return kPalette[hash % std::size(kPalette)];
}

bool DarkTextOn(uint32_t color) {
  const float r = float((color >> 16) & 0xFF), g = float((color >> 8) & 0xFF),
              b = float(color & 0xFF);
  return 0.299f * r + 0.587f * g + 0.114f * b > 140.0f;
}

void Feed::Add(double now, const Reaction& reaction) {
  std::erase_if(lines_, [&](const Line& line) { return now - line.added >= options_.lifetime; });
  lines_.push_back({now, FeedLine{reaction.position, reaction.name, reaction.emoji, reaction.text,
                                  1.0f, std::string(reaction.EmojiCode()), reaction.to_player,
                                  reaction.rival, reaction.color, reaction.friendly}});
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
  const auto seen = [&](const std::optional<ScreenPoint>& point) {
    return point && point->depth >= options.min_depth && point->depth <= options.max_depth &&
           point->x >= -options.margin && point->x <= 1.0f + options.margin &&
           point->y >= -options.margin && point->y <= 1.0f + options.margin;
  };
  // The car is in view if its middle or the point over it is on screen. A car close by can have
  // the point over its roof above the top of the screen (or its middle below the bottom): the
  // emote still goes over it, held on screen.
  const auto body = Project(camera, car);
  const auto over = Project(camera, Vec3{car.x, car.y + options.lift, car.z});
  if (!seen(body) && !seen(over)) {
    return std::nullopt;
  }
  ScreenPoint point = over ? *over : *body;
  point.x = std::clamp(point.x, options.edge, 1.0f - options.edge);
  point.y = std::clamp(point.y, options.top_room, 1.0f - options.edge);
  const float tangent = std::tan(camera.fov_y_degrees * 0.5f * 3.14159265f / 180.0f);
  const float size = options.world_size / (2.0f * std::max(point.depth, 0.1f) * tangent);
  return Placement{point.x, point.y, std::clamp(size, options.min_size, options.max_size),
                   point.depth};
}

void Bubbles::Add(double now, const Reaction& reaction) {
  std::erase_if(bubbles_, [&](const auto& entry) {
    return now - entry.second.added >= options_.lifetime;
  });
  bubbles_[reaction.car] = {now,          reaction.emoji, std::string(reaction.EmojiCode()),
                            reaction.to_player, reaction.name, reaction.text,
                            reaction.color, reaction.rival, reaction.friendly};
}

std::vector<Bubble> Bubbles::Visible(double now) const {
  std::vector<Bubble> visible;
  for (const auto& [car, entry] : bubbles_) {
    const double age = now - entry.added;
    if (age < 0.0 || age >= options_.lifetime) {
      continue;
    }
    Bubble bubble{car,         entry.emoji, 1.0f,        1.0f,        entry.emoji_code,
                  entry.to_player, entry.name, entry.text, entry.color, entry.rival,
                  entry.friendly};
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
    return now - entry.second.added < options_.lifetime;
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

DriveSettings ImprovedRivalSettings() {
  DriveSettings settings;
  settings.aggression = 1.0f;
  settings.clearance = 0.05f;
  settings.torque = 1.3f;
  return settings;
}

DriveSettings Combine(const DriveSettings& base, const DriveSettings& mood) {
  DriveSettings out = base;
  out.pace = base.pace * mood.pace;
  if (mood.aggression) {
    out.aggression = mood.aggression;
  }
  if (mood.clearance) {
    out.clearance = mood.clearance;
  }
  out.torque = std::min(2.5f, base.torque * mood.torque);
  return out;
}

float HeldSkill(float min, float max, bool far_behind, float floor, float scale, float pace) {
  if (!std::isfinite(min) || !std::isfinite(max) || max <= 0.0f) {
    min = max = 1.0f;
  }
  const float base = std::max(far_behind ? std::max(min, max) : 0.5f * (min + max), floor);
  return std::clamp(base * scale * pace, 0.3f, 1.5f);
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
      settings.torque = 1.6f;
      break;
  }
  return settings;
}

void Moods::Reset(size_t car_count) { cars_.assign(car_count, State{}); }

void Moods::SetPersonality(size_t car, const Personality& personality) {
  if (car < cars_.size()) {
    cars_[car].personality = personality;
  }
}

void Moods::Set(int car, Mood mood, double from, double seconds) {
  if (car <= 0 || size_t(car) >= cars_.size()) {
    return;
  }
  State& state = cars_[size_t(car)];
  seconds *= state.personality.mood_length;
  // A calmer mood does not cut a fired-up one short.
  if (state.mood == Mood::kFiredUp && state.until > from && mood != Mood::kFiredUp &&
      mood != Mood::kNormal) {
    return;
  }
  state.mood = mood;
  state.until = from + seconds;
}

void Moods::OnReaction(const Reaction& reaction) {
  const double t = reaction.time;
  if (reaction.car <= 0 || size_t(reaction.car) >= cars_.size()) {
    return;
  }
  const Personality& personality = cars_[size_t(reaction.car)].personality;
  switch (reaction.cause) {
    case Cause::kAiHitPlayer:
      if (personality.apologises) {
        Set(reaction.car, Mood::kSorry, t, options_.sorry_seconds);
      }
      break;
    case Cause::kAiTouchedPlayer:
      if (personality.apologises) {
        Set(reaction.car, Mood::kSorry, t, options_.touch_seconds);
      }
      break;
    case Cause::kFlareUp:
      Set(reaction.car, Mood::kFiredUp, t, options_.flare_seconds);
      break;
    case Cause::kCleanPass:
      Set(reaction.car, Mood::kGivingRoom, t, options_.room_seconds);
      break;
    case Cause::kDirtyPass:
      Set(reaction.car, Mood::kFiredUp, t, options_.fired_up_seconds);
      break;
    case Cause::kPlayerRammed:
      if (reaction.grudge >= personality.fired_up_grudge) {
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
