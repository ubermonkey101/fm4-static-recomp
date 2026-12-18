#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <set>
#include <string>
#include <vector>

#include "ai_paddock.h"
#include "ai_pressure.h"
#include "ai_drama.h"
#include "ai_lines.h"
#include "ai_names.h"
#include "ai_field.h"
#include "ai_racecraft.h"
#include "ai_reactions_logic.h"
#include "ai_steering.h"

using namespace fm4_static_recomp::aireactions;

namespace {

CarState Car(float x, float z, float vx, float vz, float fraction = 0.0f) {
  CarState car;
  car.position = {x, 0.0f, z};
  car.velocity = {vx, 0.0f, vz};
  car.lap_fraction = fraction;
  return car;
}

// The player and one AI car on a straight along +z, the lap fraction from z.
std::vector<CarState> TwoCars(float player_z, float ai_z, float ai_x = 3.0f) {
  constexpr float kPerMetre = 0.0002f;
  return {Car(0.0f, player_z, 0.0f, 40.0f, 0.1f + player_z * kPerMetre),
          Car(ai_x, ai_z, 0.0f, 40.0f, 0.1f + ai_z * kPerMetre)};
}

}  // namespace

TEST_CASE("Blame goes to the car driving into the other", "[ai_reactions]") {
  // The player behind at 40 m/s, the AI ahead at 30: the player rear-ends it.
  const auto [who, closing] =
      BlameContact(0, Car(0, 0, 0, 40), 1, Car(0, 4, 0, 30));
  REQUIRE(who == 0);
  REQUIRE(closing > 9.9f);
  REQUIRE(closing < 10.1f);

  // The AI swerving into the player's side.
  const auto [who2, closing2] = BlameContact(0, Car(0, 0, 0, 30), 1, Car(2, 0, -3, 30));
  REQUIRE(who2 == 1);
  REQUIRE(closing2 > 2.9f);

  // Apart from each other: no closing speed.
  REQUIRE(BlameContact(0, Car(0, 0, 0, -5), 1, Car(0, 4, 0, 5)).second == 0.0f);
}

TEST_CASE("A scrape is one contact until it goes quiet", "[ai_reactions]") {
  ContactMerger merger(0.5);
  for (int frame = 0; frame < 30; ++frame) {
    merger.Note({1.0 + frame / 60.0, 3, 0, 12.0f + frame % 5, 0, frame == 10 ? 6.0f : 1.0f});
  }
  merger.Note({1.2, -1, 0, 20.0f});  // the player into a wall meanwhile
  REQUIRE(merger.Flush(1.6).empty());
  const auto contacts = merger.Flush(2.0);
  REQUIRE(contacts.size() == 2);
  const Contact& cars = contacts[0];
  REQUIRE(cars.a == 0);
  REQUIRE(cars.b == 3);
  REQUIRE(cars.samples == 30);
  REQUIRE(cars.peak_intensity == 16.0f);
  REQUIRE(cars.closing_speed == 6.0f);
  REQUIRE(cars.aggressor == 0);
  const Contact& wall = contacts[1];
  REQUIRE(wall.a == 0);
  REQUIRE(wall.b == -1);
  REQUIRE(merger.Flush(10.0).empty());
}

TEST_CASE("Laps count across the line, the grid starting behind it", "[ai_reactions]") {
  RaceOrder order;
  // The player just past the line, the AI on the grid behind it.
  order.Update(0.0, {Car(0, 0, 0, 0, 0.001f), Car(0, -10, 0, 0, 0.999f)});
  REQUIRE(order.Position(0) == 1);
  REQUIRE(order.Position(1) == 2);
  order.Update(1.0, {Car(0, 0, 0, 0, 0.002f), Car(0, -10, 0, 0, 0.0005f)});
  REQUIRE(order.Progress(1) > 0.0);
  REQUIRE(order.Position(0) == 1);
  // A whole lap later.
  order.Update(2.0, {Car(0, 0, 0, 0, 0.4f), Car(0, 0, 0, 0, 0.4f)});
  order.Update(3.0, {Car(0, 0, 0, 0, 0.8f), Car(0, 0, 0, 0, 0.75f)});
  order.Update(4.0, {Car(0, 0, 0, 0, 0.01f), Car(0, 0, 0, 0, 0.9f)});
  REQUIRE(order.Progress(0) > 1.0);
  REQUIRE(order.Position(0) == 1);
}

TEST_CASE("A pass is reported once it holds, close by", "[ai_reactions]") {
  RaceOrder order;
  // The AI 5 m ahead, then the player draws level and passes.
  REQUIRE(order.Update(0.0, TwoCars(0.0f, 5.0f)).empty());
  REQUIRE(order.Update(0.5, TwoCars(6.0f, 5.0f)).empty());  // ahead, not held yet
  REQUIRE(order.Update(1.0, TwoCars(7.0f, 5.0f)).empty());
  const auto passes = order.Update(1.3, TwoCars(8.0f, 5.0f));
  REQUIRE(passes.size() == 1);
  REQUIRE(passes[0].passer == 0);
  REQUIRE(passes[0].passed == 1);
  REQUIRE(order.Position(0) == 1);

  // Side by side, trading places every few frames: nothing.
  for (int frame = 0; frame < 60; ++frame) {
    const float wobble = frame % 20 < 10 ? 0.5f : -0.5f;
    REQUIRE(order.Update(2.0 + frame / 60.0, TwoCars(100.0f + wobble, 100.0f)).empty());
  }
}

TEST_CASE("A swap far away is not a pass", "[ai_reactions]") {
  RaceOrder order;
  order.Update(0.0, TwoCars(0.0f, 5.0f));
  // The AI 80 m to the side (a reset to the track, a parallel road).
  order.Update(1.0, TwoCars(10.0f, 5.0f, 80.0f));
  REQUIRE(order.Update(2.0, TwoCars(10.0f, 5.0f, 80.0f)).empty());
  // It stays behind: no pass later either.
  REQUIRE(order.Update(3.0, TwoCars(20.0f, 5.0f)).empty());
}

TEST_CASE("Rams make a grudge and the reply gets angrier", "[ai_reactions]") {
  RaceOrder order;
  const auto cars = TwoCars(0.0f, 5.0f);
  order.Update(0.0, cars);
  Director director;
  director.Reset(2);

  Contact light{0, 1, 0.0, 0.2, 12.0f, 10, 0, 1.0f};
  auto reply = director.OnContact(light, order, cars);
  REQUIRE(reply);
  REQUIRE(reply->emoji == Emoji::kUnamused);
  REQUIRE(director.Grudge(1) == 0);

  Contact hard{0, 1, 10.0, 10.3, 25.0f, 20, 0, 8.0f};
  reply = director.OnContact(hard, order, cars);
  REQUIRE(reply);
  REQUIRE(reply->emoji == Emoji::kCursing);
  REQUIRE(reply->car == 1);
  REQUIRE(reply->position == 1);
  REQUIRE(director.Grudge(1) == 1);

  // Within the cooldown: remembered, not said.
  hard.start = hard.end = 11.0;
  REQUIRE_FALSE(director.OnContact(hard, order, cars));
  REQUIRE(director.Grudge(1) == 2);

  hard.start = hard.end = 20.0;
  reply = director.OnContact(hard, order, cars);
  REQUIRE(reply);
  REQUIRE(reply->emoji == Emoji::kRage);
  REQUIRE(reply->text.find('3') != std::string::npos);  // it counts
  REQUIRE(reply->priority);
}

TEST_CASE("The AI says sorry when it hits the player", "[ai_reactions]") {
  RaceOrder order;
  const auto cars = TwoCars(0.0f, 5.0f);
  order.Update(0.0, cars);
  Director director;
  const auto reply = director.OnContact({0, 1, 0.0, 0.1, 20.0f, 5, 1, 6.0f}, order, cars);
  REQUIRE(reply);
  REQUIRE(reply->emoji == Emoji::kCollision);
  REQUIRE(director.Grudge(1) == 0);
}

TEST_CASE("Passes: clean, dirty, and the AI's own", "[ai_reactions]") {
  RaceOrder order;
  const auto cars = TwoCars(0.0f, 5.0f);
  order.Update(0.0, cars);
  Director director;
  director.Reset(2);

  auto reply = director.OnOvertake({0.0, 0, 1}, order);
  REQUIRE(reply);
  REQUIRE(reply->emoji == Emoji::kThumbsUp);

  reply = director.OnOvertake({10.0, 1, 0}, order);
  REQUIRE(reply);
  REQUIRE(reply->emoji == Emoji::kWave);

  // Hit it, then pass it within five seconds.
  director.OnContact({0, 1, 20.0, 20.2, 18.0f, 8, 0, 3.0f}, order, cars);
  reply = director.OnOvertake({24.0, 0, 1}, order);
  REQUIRE(reply);
  REQUIRE(reply->emoji == Emoji::kRage);
  REQUIRE(director.Grudge(1) == 2);

  // Now it holds a grudge when it gets back past.
  reply = director.OnOvertake({40.0, 1, 0}, order);
  REQUIRE(reply);
  REQUIRE(reply->emoji == Emoji::kSmirk);
}

TEST_CASE("A hard wall hit makes the nearest AI laugh, sometimes", "[ai_reactions]") {
  RaceOrder order;
  std::vector<CarState> cars = {Car(0, 0, 0, 0), Car(0, -200, 0, 30), Car(5, -20, 0, 30)};
  order.Update(0.0, cars);
  Director director;
  director.Reset(3);
  auto reply = director.OnContact({0, -1, 5.0, 5.5, 40.0f, 30, -1, 0.0f}, order, cars);
  REQUIRE(reply);
  REQUIRE(reply->car == 2);
  REQUIRE(reply->emoji == Emoji::kJoy);
  // Not again so soon, and not for a soft touch.
  REQUIRE_FALSE(director.OnContact({0, -1, 10.0, 10.5, 40.0f, 30, -1, 0.0f}, order, cars));
  // Scraping along a wall.
  REQUIRE_FALSE(director.OnContact({0, -1, 40.0, 40.5, 16.0f, 300, -1, 0.0f}, order, cars));
}

TEST_CASE("The feed keeps the newest lines and fades them", "[ai_reactions]") {
  Feed feed;
  Reaction reaction;
  for (int i = 0; i < 6; ++i) {
    reaction.text = std::to_string(i);
    reaction.position = i + 1;
    feed.Add(i * 0.1, reaction);
  }
  auto lines = feed.Visible(0.6);
  REQUIRE(lines.size() == 4);
  REQUIRE(lines.front().text == "2");
  REQUIRE(lines.back().text == "5");
  REQUIRE(lines.back().alpha < 1.0f);  // still fading in
  REQUIRE(feed.Visible(3.0).front().alpha == 1.0f);
  REQUIRE(feed.Visible(6.1).back().alpha < 1.0f);  // fading out
  REQUIRE(feed.Active(6.4));
  REQUIRE_FALSE(feed.Active(6.6));
  REQUIRE(feed.Visible(6.6).empty());
}

TEST_CASE("Every emoji has an image name", "[ai_reactions]") {
  for (size_t i = 0; i < size_t(Emoji::kCount); ++i) {
    REQUIRE(EmojiCodePoint(Emoji(i)).size() >= 5);
  }
}

TEST_CASE("A short hard tap counts by its impact once the cars have parted", "[ai_reactions]") {
  RaceOrder order;
  const auto cars = TwoCars(0.0f, 5.0f);
  order.Update(0.0, cars);
  Director director;
  // One frame, no closing speed left, a strong impact.
  auto reply = director.OnContact({0, 1, 1.0, 1.0, 60.0f, 1, 0, 0.0f}, order, cars);
  REQUIRE(reply);
  REQUIRE(reply->emoji == Emoji::kCursing);
  REQUIRE(director.Grudge(1) == 1);
  // A medium one.
  reply = director.OnContact({0, 1, 10.0, 10.0, 30.0f, 1, 0, 0.0f}, order, cars);
  REQUIRE(reply);
  REQUIRE(reply->emoji == Emoji::kTriumph);  // the second hit: "Again?!"
  REQUIRE(director.Grudge(1) == 2);
}

TEST_CASE("A dirty pass is said even right after another reply", "[ai_reactions]") {
  RaceOrder order;
  const auto cars = TwoCars(0.0f, 5.0f);
  order.Update(0.0, cars);
  Director director;
  auto reply = director.OnContact({0, 1, 10.0, 10.0, 30.0f, 3, 0, 1.0f}, order, cars);
  REQUIRE(reply);
  REQUIRE(reply->emoji == Emoji::kAngry);
  // A clean pass this soon would wait; a dirty one does not.
  reply = director.OnOvertake({11.5, 0, 1}, order);
  REQUIRE(reply);
  REQUIRE(reply->emoji == Emoji::kRage);
  // Still at most one line a second.
  REQUIRE_FALSE(director.OnContact({0, 1, 12.0, 12.0, 80.0f, 1, 0, 0.0f}, order, cars));
}

namespace {

// A camera at `eye` looking along +x (world y up), as the game keeps one: the view matrix's
// columns are the camera's right, up and ahead axes.
std::array<float, 20> CameraValues(Vec3 eye) {
  const Vec3 right{0, 0, -1}, up{0, 1, 0}, ahead{1, 0, 0};
  const auto dot = [](Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
  return {right.x, up.x, ahead.x, 0,  //
          right.y, up.y, ahead.y, 0,  //
          right.z, up.z, ahead.z, 0,  //
          -dot(eye, right), -dot(eye, up), -dot(eye, ahead), 1,
          56.27f, 1.778f, 0.3f, 7500.0f};
}

}  // namespace

TEST_CASE("The game's camera is read and checked", "[ai_reactions]") {
  auto values = CameraValues({10, 2, 5});
  const auto camera = ParseCamera(values);
  REQUIRE(camera);
  const Vec3 eye = CameraEye(*camera);
  REQUIRE(std::fabs(eye.x - 10) < 1e-4f);
  REQUIRE(std::fabs(eye.y - 2) < 1e-4f);
  REQUIRE(std::fabs(eye.z - 5) < 1e-4f);
  // Not a rotation, or no sane field of view: not a camera.
  values[0] = 2.0f;
  REQUIRE_FALSE(ParseCamera(values));
  values = CameraValues({10, 2, 5});
  values[16] = 0.0f;
  REQUIRE_FALSE(ParseCamera(values));
  values = CameraValues({10, 2, 5});
  values[19] = std::nanf("");
  REQUIRE_FALSE(ParseCamera(values));
}

TEST_CASE("Points project onto the screen", "[ai_reactions]") {
  const auto camera = *ParseCamera(CameraValues({0, 0, 0}));
  // Straight ahead: the middle.
  auto point = Project(camera, {20, 0, 0});
  REQUIRE(point);
  REQUIRE(std::fabs(point->x - 0.5f) < 1e-4f);
  REQUIRE(std::fabs(point->y - 0.5f) < 1e-4f);
  REQUIRE(std::fabs(point->depth - 20) < 1e-4f);
  // Above: higher on screen. To the camera's right (-z here): further right.
  point = Project(camera, {20, 3, -3});
  REQUIRE(point->y < 0.5f);
  REQUIRE(point->x > 0.5f);
  // At the top edge of a 56.27 degree view.
  point = Project(camera, {10, 10 * std::tan(28.135f * 3.14159265f / 180.0f), 0});
  REQUIRE(std::fabs(point->y) < 1e-3f);
  // Behind the camera: nowhere.
  REQUIRE_FALSE(Project(camera, {-5, 0, 0}));
}

TEST_CASE("An emote sits over its car and shrinks with distance", "[ai_reactions]") {
  const auto camera = *ParseCamera(CameraValues({0, 1, 0}));
  const auto near = PlaceOverCar(camera, {8, 0, 0});
  const auto far = PlaceOverCar(camera, {60, 0, 0});
  REQUIRE(near);
  REQUIRE(far);
  REQUIRE(near->y < 0.5f);  // above the car, which is below the camera
  REQUIRE(near->size > far->size);
  REQUIRE(far->size >= PlaceOptions{}.min_size);
  REQUIRE(near->size <= PlaceOptions{}.max_size);
  // Beside the camera, too far, behind or off to the side: none.
  REQUIRE_FALSE(PlaceOverCar(camera, {0.3f, 0, 0}));
  REQUIRE_FALSE(PlaceOverCar(camera, {500, 0, 0}));
  REQUIRE_FALSE(PlaceOverCar(camera, {-20, 0, 0}));
  REQUIRE_FALSE(PlaceOverCar(camera, {10, 0, 40}));
}

TEST_CASE("Each car keeps its newest emote, which pops in and fades", "[ai_reactions]") {
  Bubbles bubbles;
  Reaction reaction;
  reaction.car = 3;
  reaction.emoji = Emoji::kAngry;
  bubbles.Add(0.0, reaction);
  reaction.emoji = Emoji::kRage;
  bubbles.Add(1.0, reaction);
  reaction.car = 5;
  reaction.emoji = Emoji::kWave;
  bubbles.Add(1.0, reaction);
  auto visible = bubbles.Visible(1.0 + 0.2);
  REQUIRE(visible.size() == 2);
  REQUIRE(visible[0].car == 3);
  REQUIRE(visible[0].emoji == Emoji::kRage);
  REQUIRE(visible[0].scale > 1.0f);  // still popping
  visible = bubbles.Visible(1.0 + 1.0);
  REQUIRE(visible[0].alpha == 1.0f);
  REQUIRE(visible[0].scale == 1.0f);
  REQUIRE(bubbles.Visible(1.0 + 3.3)[0].alpha < 0.5f);
  REQUIRE(bubbles.Active(1.0 + 3.4));
  REQUIRE_FALSE(bubbles.Active(1.0 + 3.5));
  REQUIRE(bubbles.Visible(5.0).empty());
}

namespace {

Reaction Said(double time, int car, Cause cause, int grudge = 0) {
  Reaction reaction;
  reaction.time = time;
  reaction.car = car;
  reaction.cause = cause;
  reaction.grudge = grudge;
  return reaction;
}

}  // namespace

TEST_CASE("Replies set a mood for a while", "[ai_reactions]") {
  Moods moods;
  moods.Reset(4);
  moods.OnReaction(Said(10.0, 1, Cause::kAiHitPlayer));
  moods.OnReaction(Said(10.0, 2, Cause::kCleanPass));
  moods.OnReaction(Said(10.0, 3, Cause::kPlayerRammed, 1));
  REQUIRE(moods.Get(1, 12.0) == Mood::kSorry);
  REQUIRE(moods.Get(1, 18.0) == Mood::kNormal);
  REQUIRE(moods.Get(2, 14.0) == Mood::kGivingRoom);
  REQUIRE(moods.Get(2, 15.0) == Mood::kNormal);
  REQUIRE(moods.Get(3, 11.0) == Mood::kNormal);  // a first ram: angry, not fired up
  moods.OnReaction(Said(12.0, 3, Cause::kPlayerRammed, 2));
  REQUIRE(moods.Get(3, 20.0) == Mood::kFiredUp);
  REQUIRE(moods.Get(3, 32.0) == Mood::kNormal);
  // The player is never given a mood.
  moods.OnReaction(Said(12.0, 0, Cause::kAiHitPlayer));
  REQUIRE(moods.Get(0, 13.0) == Mood::kNormal);
}

TEST_CASE("A fired-up driver stays fired up until it gets even", "[ai_reactions]") {
  Moods moods;
  moods.Reset(2);
  moods.OnReaction(Said(0.0, 1, Cause::kDirtyPass, 1));
  moods.OnReaction(Said(2.0, 1, Cause::kCleanPass));
  REQUIRE(moods.Get(1, 3.0) == Mood::kFiredUp);
  moods.OnReaction(Said(5.0, 1, Cause::kPayback, 1));
  REQUIRE(moods.Get(1, 6.0) == Mood::kNormal);
}

TEST_CASE("Each mood changes the driver as tested", "[ai_reactions]") {
  REQUIRE(SettingsFor(Mood::kNormal) == DriveSettings{});
  REQUIRE(SettingsFor(Mood::kSorry).pace < 1.0f);
  REQUIRE(*SettingsFor(Mood::kSorry).aggression == 0.0f);
  REQUIRE(*SettingsFor(Mood::kGivingRoom).clearance > 1.0f);
  REQUIRE(SettingsFor(Mood::kGivingRoom).pace == 1.0f);
  REQUIRE(SettingsFor(Mood::kFiredUp).torque > 1.0f);
}

TEST_CASE("Replies carry their cause and the grudge", "[ai_reactions]") {
  RaceOrder order;
  const auto cars = TwoCars(0.0f, 5.0f);
  order.Update(0.0, cars);
  Director director;
  auto reply = director.OnContact({0, 1, 1.0, 1.0, 60.0f, 1, 0, 0.0f}, order, cars);
  REQUIRE(reply->cause == Cause::kPlayerRammed);
  REQUIRE(reply->grudge == 1);
  reply = director.OnContact({0, 1, 10.0, 10.0, 60.0f, 1, 1, 6.0f}, order, cars);
  REQUIRE(reply->cause == Cause::kAiHitPlayer);
}

TEST_CASE("Driver names lose the AI mark and the feed carries them", "[ai_reactions]") {
  REQUIRE(DriverName(u"(AI) M. Collins") == "M. Collins");
  REQUIRE(DriverName(u"Player One ") == "Player One");
  REQUIRE(DriverName(u"(AI) J. M\u00fcller") == "J. M\xc3\xbcller");
  REQUIRE(DriverName(std::u16string_view(u"(AI) A. Shek\0junk", 17)) == "A. Shek");
  REQUIRE(DriverName(u"") == "");
  REQUIRE(DriverLabel("", 5) == "P5");
  REQUIRE(DriverLabel("A. Shek", 5) == "A. Shek");

  Feed feed;
  Reaction reaction;
  reaction.position = 3;
  reaction.name = "R. Reich";
  reaction.text = "hey";
  feed.Add(0.0, reaction);
  const auto lines = feed.Visible(1.0);
  REQUIRE(lines.size() == 1);
  REQUIRE(lines[0].name == "R. Reich");
  REQUIRE(lines[0].position == 3);
}

TEST_CASE("Replies vary their words but keep the meaning", "[ai_reactions]") {
  RaceOrder order;
  const auto cars = TwoCars(0.0f, 5.0f);
  order.Update(0.0, cars);
  Director::Options options;
  options.seed = 7;
  Director director(options);
  director.Reset(2);
  std::set<std::string> said;
  std::string last;
  for (int i = 0; i < 40; ++i) {
    // The AI passes the player again and again: always a wave, never the same words twice.
    const auto reply = director.OnOvertake(Overtake{i * 10.0, 1, 0}, order);
    REQUIRE(reply);
    REQUIRE(reply->emoji == Emoji::kWave);
    REQUIRE(reply->cause == Cause::kAiPassed);
    REQUIRE(reply->text != last);
    last = reply->text;
    said.insert(reply->text);
  }
  REQUIRE(said.size() >= 4);
  REQUIRE(said.contains("See ya!"));
}

TEST_CASE("A reply soon after another is less likely to be shown", "[ai_reactions]") {
  ShowGate::Options options;
  options.seed = 3;
  ShowGate gate(options);
  REQUIRE(gate.Chance(0.0, false) == 1.0f);
  REQUIRE(gate.Admit(0.0, false));
  REQUIRE(std::abs(gate.Chance(1.0, false) - (0.35f)) < 1e-5f);
  REQUIRE(gate.Chance(1.0, true) == 1.0f);  // what matters most is always shown
  REQUIRE(gate.Admit(1.0, true));
  REQUIRE(std::abs(gate.Chance(2.0, false) - (0.35f * 0.35f)) < 1e-5f);
  REQUIRE(std::abs(gate.Chance(8.5, false) - (0.35f)) < 1e-5f);  // the first one has gone
  REQUIRE(gate.Chance(9.5, false) == 1.0f);

  // Over many tries, about the chance.
  int shown = 0;
  for (int i = 0; i < 2000; ++i) {
    gate.Reset();
    gate.Admit(0.0, false);
    shown += gate.Admit(1.0, false) ? 1 : 0;
  }
  REQUIRE(shown > 600);
  REQUIRE(shown < 800);
}

TEST_CASE("Every AI driver has a one-word name that fits its personality", "[ai_reactions]") {
  std::set<std::string_view> names;
  std::set<uint16_t> keys;
  for (const DriverAlias& alias : DriverAliases()) {
    INFO(alias.name);
    REQUIRE(names.insert(alias.name).second);
    REQUIRE(keys.insert(alias.key).second);
    REQUIRE(alias.name.size() <= 9);
    REQUIRE(std::ranges::all_of(alias.name, [](char c) { return std::isalpha(uint8_t(c)); }));
    REQUIRE(PersonalityFor(alias.original).temperament == alias.temperament);
    REQUIRE(OriginalName(alias.name) == alias.original);
    REQUIRE(IsDriverNameKey(alias.key));
  }
  REQUIRE(names.size() == 109);
  const DriverAlias& first = DriverAliases().front();
  REQUIRE(AliasForText(first.key, u"J.Davis") == std::u16string(first.name.begin(), first.name.end()));
  // Another table's string under the same key, and another key.
  REQUIRE_FALSE(AliasForText(first.key, u"Hood scoop").has_value());
  REQUIRE_FALSE(AliasForText(0x0001, u"J.Davis").has_value());
  REQUIRE(OriginalName("Player One") == "Player One");
}

TEST_CASE("A driver's name gives the same personality every time", "[ai_reactions]") {
  REQUIRE(PersonalityFor("M. Collins") == PersonalityFor("M. Collins"));
  REQUIRE_FALSE(PersonalityFor("M. Collins").plain);
  std::set<Temperament> seen;
  for (int i = 0; i < 60; ++i) {
    const Personality p = PersonalityFor("Driver " + std::to_string(i));
    seen.insert(p.temperament);
    REQUIRE(p.confidence >= 0.05f);
    REQUIRE(p.confidence <= 0.95f);
  }
  REQUIRE(seen.size() == size_t(Temperament::kCount));
  REQUIRE(TemperamentName(Temperament::kSulker) == "sulker");
}

TEST_CASE("A hit both drove into is a racing incident, with no grudge", "[ai_reactions]") {
  // Head-on at the same speed: shared evenly. A rear-end: not shared.
  REQUIRE(SharedBlame(Car(0, 0, 0, 10), Car(0, 4, 0, -10)) > 0.99f);
  REQUIRE(SharedBlame(Car(0, 0, 0, 40), Car(0, 4, 0, 30)) == 0.0f);

  RaceOrder order;
  const auto cars = TwoCars(0.0f, 5.0f);
  order.Update(0.0, cars);
  Director director;
  director.Reset(2);
  Contact both{0, 1, 0.0, 0.3, 30.0f, 10, 0, 4.0f, 0.8f};
  const auto reply = director.OnContact(both, order, cars);
  REQUIRE(reply);
  REQUIRE(reply->cause == Cause::kRacingIncident);
  REQUIRE(director.Grudge(1) == 0);
  REQUIRE(director.Hits(1) == 0);
}

TEST_CASE("Temperaments change how drivers take things", "[ai_reactions]") {
  RaceOrder order;
  const auto cars = TwoCars(0.0f, 5.0f);
  order.Update(0.0, cars);
  Director::Options options;
  options.seed = 11;
  Director director(options);
  director.Reset(2);
  Moods moods;
  moods.Reset(2);
  const Personality hothead = PersonalityOf(Temperament::kHothead);
  director.SetPersonality(1, hothead);
  moods.SetPersonality(1, hothead);

  // One medium ram is enough to fire a hothead up, and for longer.
  Contact ram{0, 1, 0.0, 0.2, 30.0f, 10, 0, 3.0f};
  auto reply = director.OnContact(ram, order, cars);
  REQUIRE(reply);
  moods.OnReaction(*reply);
  REQUIRE(moods.Get(1, 20.0) == Mood::kFiredUp);
  REQUIRE(moods.Get(1, 25.0) == Mood::kFiredUp);  // 20 s x 1.3
  REQUIRE(moods.Get(1, 27.0) == Mood::kNormal);

  // A hothead that hits the player does not back off.
  Contact hit{0, 1, 40.0, 40.2, 60.0f, 10, 1, 8.0f};
  reply = director.OnContact(hit, order, cars);
  REQUIRE(reply);
  REQUIRE(reply->cause == Cause::kAiHitPlayer);
  moods.OnReaction(*reply);
  REQUIRE(moods.Get(1, 41.0) == Mood::kNormal);

  // A hothead's words come from its own lines or the shared ones.
  const std::set<std::string> allowed = {"Eat my dust!", "Too slow!", "Later, loser!", "See ya!",
                                         "Coming through!", "Bye bye!", "Later!",
                                         "Catch me if you can!"};
  Director fresh(options);
  fresh.Reset(2);
  fresh.SetPersonality(1, hothead);
  bool own = false;
  for (int i = 0; i < 30; ++i) {
    const auto pass = fresh.OnOvertake(Overtake{i * 10.0, 1, 0}, order);
    REQUIRE(pass);
    REQUIRE(allowed.contains(pass->text));
    own |= pass->text == "Eat my dust!" || pass->text == "Too slow!" || pass->text == "Later, loser!";
  }
  REQUIRE(own);
}

TEST_CASE("Grudges fade, and an old one flares up when the player is near again",
          "[ai_reactions]") {
  RaceOrder order;
  auto cars = TwoCars(0.0f, 5.0f);
  order.Update(0.0, cars);
  Director director;
  director.Reset(2);

  // A gentleman lets a ram go after half a minute.
  director.SetPersonality(1, PersonalityOf(Temperament::kGentleman));
  Contact ram{0, 1, 0.0, 0.2, 30.0f, 10, 0, 3.0f};
  REQUIRE(director.OnContact(ram, order, cars));
  REQUIRE(director.GrudgeAt(1, 10.0) == 1);
  REQUIRE(director.GrudgeAt(1, 31.0) == 0);

  // A sulker does not, and says so when the player comes back.
  Director sulky;
  sulky.Reset(2);
  sulky.SetPersonality(1, PersonalityOf(Temperament::kSulker));
  REQUIRE(sulky.OnContact(ram, order, cars));
  REQUIRE_FALSE(sulky.OnNear(1.0, order, cars));  // still close from the ram: no flare
  cars = TwoCars(0.0f, 80.0f);
  REQUIRE_FALSE(sulky.OnNear(35.0, order, cars));  // far apart
  cars = TwoCars(0.0f, 8.0f);
  const auto flare = sulky.OnNear(40.0, order, cars);
  REQUIRE(flare);
  REQUIRE(flare->cause == Cause::kFlareUp);
  REQUIRE_FALSE(sulky.OnNear(41.0, order, cars));  // once

  // A plain driver never flares.
  Director plain;
  plain.Reset(2);
  REQUIRE(plain.OnContact(ram, order, TwoCars(0.0f, 5.0f)));
  REQUIRE_FALSE(plain.OnNear(35.0, order, TwoCars(0.0f, 80.0f)));
  REQUIRE_FALSE(plain.OnNear(40.0, order, TwoCars(0.0f, 8.0f)));
}

TEST_CASE("Reputation moves with the player's conduct", "[ai_reactions]") {
  Reputation reputation;
  REQUIRE(Reputation::Label(reputation.score()) == "FAIR");
  REQUIRE(reputation.Apply(Conduct::kCleanPass) == 2.0f);
  REQUIRE(reputation.Apply(Conduct::kDirtyPass) == -8.0f);
  REQUIRE(Reputation::Label(reputation.score()) == "ROUGH");
  for (int i = 0; i < 40; ++i) {
    reputation.Apply(Conduct::kHardRam);
  }
  REQUIRE(reputation.score() == -100.0f);
  REQUIRE(Reputation::Label(reputation.score()) == "DIRTY");
  REQUIRE(Reputation::Label(40.0f) == "CLEAN");

  // The Director reports every ram and pass, said or not.
  RaceOrder order;
  const auto cars = TwoCars(0.0f, 5.0f);
  order.Update(0.0, cars);
  Director director;
  director.Reset(2);
  Contact hard{0, 1, 10.0, 10.3, 25.0f, 20, 0, 8.0f};
  director.OnContact(hard, order, cars);
  hard.start = hard.end = 11.0;
  REQUIRE_FALSE(director.OnContact(hard, order, cars));  // in the cooldown: not said
  const auto conduct = director.TakeConduct();
  REQUIRE(conduct.size() == 2);
  REQUIRE(conduct[1].conduct == Conduct::kHardRam);
  REQUIRE(director.TakeConduct().empty());
  REQUIRE(director.Wrongs(1) == 2);
}

TEST_CASE("The reputation meter shows at the start and after a change", "[ai_reactions]") {
  ReputationMeter meter;
  REQUIRE_FALSE(meter.Visible(0.0));
  meter.ShowStart(10.0, 12.0f);
  REQUIRE(meter.Visible(10.1));
  REQUIRE(meter.Visible(10.1)->alpha < 1.0f);  // fading in
  REQUIRE(meter.Visible(12.0)->alpha == 1.0f);
  REQUIRE(meter.Visible(12.0)->change == 0.0f);
  REQUIRE_FALSE(meter.Visible(16.1));
  meter.ShowChange(20.0, 4.0f, -8.0f);
  REQUIRE(meter.Visible(21.0)->change == -8.0f);
  REQUIRE(meter.Visible(21.0)->score == 4.0f);
  REQUIRE_FALSE(meter.Visible(24.1));
}

TEST_CASE("Drivers remember the player between races", "[ai_reactions]") {
  std::mt19937 random(1);
  Paddock paddock;
  paddock.reputation = -12.5f;
  paddock.drivers["M. Collins"].rivalry = 4.0f;
  // Left before the flag: grudges are kept, rivalries stay as they were.
  REQUIRE(paddock.Record({{"M. Collins", 2.0f, 0.0f, true}, {"R. Reich", 0.0f, 3.0f, false},
                          {"", 1.0f, 0.0f, true}}, false, random).empty());
  REQUIRE(paddock.races == 1);
  REQUIRE(paddock.bond_wait == 0);
  REQUIRE(paddock.drivers.size() == 2);
  const DriverRecord* collins = paddock.Find("M. Collins");
  REQUIRE(collins);
  REQUIRE(std::abs(collins->grudge - 1.2f) < 1e-4f);
  REQUIRE(paddock.Rival(*collins));
  REQUIRE(collins->beaten_last);
  REQUIRE(collins->player_ahead == 1);
  REQUIRE_FALSE(paddock.Rival(*paddock.Find("R. Reich")));

  // Through the file and back.
  paddock.bond_wait = 1;
  paddock.bond_due = 3;
  paddock.drivers["R. Reich"].closeness = 2.5f;
  paddock.drivers["R. Reich"].contested = 1;
  paddock.drivers["R. Reich"].tone = -1.0f;
  const Paddock loaded = Paddock::Parse(paddock.Serialize());
  REQUIRE(loaded.reputation == -12.5f);
  REQUIRE(loaded.races == 1);
  REQUIRE(loaded.bond_wait == 1);
  REQUIRE(loaded.bond_due == 3);
  REQUIRE(*loaded.Find("M. Collins") == *paddock.Find("M. Collins"));
  REQUIRE(*loaded.Find("R. Reich") == *paddock.Find("R. Reich"));

  // Quiet races: the rivalry fades and, in the end, is told to be over.
  Paddock later = loaded;
  std::vector<Bond> ended;
  for (int race = 0; race < 10 && ended.empty(); ++race) {
    ended = later.Record({{"M. Collins", 0.0f, 1.0f, false}}, true, random);
  }
  REQUIRE(ended.size() == 1);
  REQUIRE(ended[0].kind == BondKind::kRivalOver);
  REQUIRE_FALSE(later.Rival(*later.Find("M. Collins")));

  // Broken lines are skipped.
  const Paddock odd = Paddock::Parse("garbage\nreputation|x\ndriver||grudge=1\ndriver|A|races=2\r\n");
  REQUIRE(odd.reputation == 0.0f);
  REQUIRE(odd.drivers.size() == 1);
  REQUIRE(odd.Find("A")->races == 2);
}

TEST_CASE("One rivalry or friendship every two to four races", "[ai_reactions]") {
  for (uint32_t seed = 1; seed <= 60; ++seed) {
    std::mt19937 random(seed);
    Paddock paddock;
    int since = 0, made = 0;
    for (int race = 0; race < 40; ++race) {
      std::vector<Paddock::Result> results;
      for (int i = 0; i < 11; ++i) {
        Paddock::Result result{std::string("D") + char('a' + i)};
        result.points = 2.0f + float(i % 5);
        result.friend_chance = 0.4f;
        results.push_back(result);
      }
      const auto bonds = paddock.Record(results, true, random);
      ++since;
      REQUIRE(bonds.size() <= 1);
      if (!bonds.empty()) {
        REQUIRE(since >= 2);
        REQUIRE(since <= 4);
        since = 0;
        ++made;
      }
      REQUIRE(paddock.Rivals() <= 3);
      REQUIRE(paddock.Friends() <= 1);
      if (made == 4 || paddock.Rivals() == 3) {
        break;  // the house is full, and everyone in it is fresh
      }
    }
    REQUIRE(made >= 3);
  }
}

TEST_CASE("A cooled rivalry gives way to a new one; older files keep the strongest", "[ai_reactions]") {
  std::mt19937 random(3);
  Paddock paddock = Paddock::Parse(
      "races|9\ndriver|A|rivalry=3\ndriver|B|rivalry=2.5\ndriver|C|rivalry=2.1\n"
      "driver|D|rivalry=3\ndriver|E|friendship=2.5\ndriver|F|friendship=2.6\n");
  REQUIRE(paddock.Rivals() == 3);
  REQUIRE_FALSE(paddock.Rival(*paddock.Find("C")));
  REQUIRE(paddock.Friends() == 1);
  REQUIRE(paddock.Friend(*paddock.Find("F")));
  std::vector<Bond> bonds;
  for (int race = 0; race < 4 && bonds.empty(); ++race) {
    Paddock::Result busy{"G"};
    busy.points = 4.0f;
    bonds = paddock.Record({busy}, true, random);
  }
  REQUIRE(bonds.size() == 1);
  REQUIRE(bonds[0].kind == BondKind::kNewRival);
  REQUIRE(bonds[0].name == "G");
  REQUIRE(bonds[0].replaced == "B");
  REQUIRE(paddock.Rivals() == 3);
}

TEST_CASE("Only answers to the player are for everyone", "[ai_reactions]") {
  REQUIRE(IdleTalk(Cause::kRadio, true));
  REQUIRE(IdleTalk(Cause::kGesture, false));
  REQUIRE(IdleTalk(Cause::kMistake, true));
  REQUIRE(IdleTalk(Cause::kContact, false));  // between two others
  REQUIRE_FALSE(IdleTalk(Cause::kContact, true));
  REQUIRE_FALSE(IdleTalk(Cause::kCleanPass, true));
}

TEST_CASE("A rival greets the player, and comes back sharper after losing", "[ai_reactions]") {
  RaceOrder order;
  const auto cars = TwoCars(0.0f, 5.0f);
  order.Update(0.0, cars);
  Director director;
  director.Reset(2);
  REQUIRE_FALSE(director.OnStart(0.0, order));  // no rivals
  director.Remember(1, 0.0, 1.2f, 0.0f, 3.0f, true, true);
  REQUIRE(director.GrudgeAt(1, 1.0) == 1);
  const auto hello = director.OnStart(1.0, order);
  REQUIRE(hello);
  REQUIRE(hello->cause == Cause::kRivalGreeting);
  REQUIRE(hello->emoji == Emoji::kSmirk);  // out for revenge

  const DriveSettings improved = Combine(ImprovedRivalSettings(), SettingsFor(Mood::kNormal));
  REQUIRE(improved.aggression == 1.0f);
  // A mood still has its say over the driver's own settings.
  const DriveSettings sorry = Combine(ImprovedRivalSettings(), SettingsFor(Mood::kSorry));
  REQUIRE(sorry.aggression == 0.0f);
  REQUIRE(sorry.pace < 1.0f);
  REQUIRE(Combine(DriveSettings{}, SettingsFor(Mood::kNormal)) == DriveSettings{});
}

TEST_CASE("Proximity knows who is close behind or alongside whom", "[ai_reactions]") {
  Proximity proximity;
  proximity.Reset(3);
  // All heading +z at 30 m/s: car 1 eight metres behind car 0, car 2 alongside car 0.
  std::vector<CarState> cars = {Car(0, 100, 0, 30), Car(0.5f, 92, 0, 30), Car(3.0f, 101, 0, 30)};
  for (int i = 0; i <= 40; ++i) {
    proximity.Update(i * 0.1, cars);
  }
  REQUIRE(proximity.PressedBy(0) == 2);  // the nearest: alongside
  REQUIRE(proximity.Alongside(0));
  REQUIRE(proximity.Chasing(1) == 0);
  REQUIRE(proximity.ChasingSeconds(1, 4.0) > 3.9);
  REQUIRE(proximity.PressedBy(1) == -1);
  // Car 1 falls back out of range: the chase ends after the gap.
  cars[1] = Car(0.5f, 60, 0, 30);
  proximity.Update(5.0, cars);
  REQUIRE(proximity.Chasing(1) == -1);
  // Stopped cars are not racing.
  proximity.Update(6.0, {Car(0, 100, 0, 0), Car(0, 92, 0, 0), Car(3, 101, 0, 0)});
  REQUIRE(proximity.PressedBy(0) == -1);
}

TEST_CASE("The player's skill comes from their pace against the field", "[ai_reactions]") {
  PlayerSkill skill;
  REQUIRE(skill.Skill() == 0.5f);
  // The player 10% faster than the field for 30 s.
  for (int i = 0; i <= 60; ++i) {
    const double t = i * 0.5;
    skill.Update(t, {t * 0.011, t * 0.010, t * 0.010, t * 0.0102});
  }
  REQUIRE(skill.Skill() > 0.95f);
  PlayerSkill slow;
  for (int i = 0; i <= 60; ++i) {
    const double t = i * 0.5;
    slow.Update(t, {t * 0.0088, t * 0.010, t * 0.010});
  }
  REQUIRE(slow.Skill() == 0.0f);
}

TEST_CASE("Drivers tire under pressure and get sloppy", "[ai_reactions]") {
  Proximity proximity;
  proximity.Reset(2);
  Fatigue fatigue(FatigueOptions{}, 5);
  fatigue.Reset(2);
  // Car 1 pressed from behind by the player.
  const std::vector<CarState> cars = {Car(0, 92, 0, 30), Car(0, 100, 0, 30)};
  bool sloppy = false;
  for (int i = 0; i <= 1200; ++i) {
    const double t = i * 0.1;
    proximity.Update(t, cars);
    fatigue.Update(t, 0.1, proximity);
    sloppy |= !fatigue.TakeNewlySloppy().empty();
  }
  REQUIRE(fatigue.Level(1) > 0.9f);
  REQUIRE(fatigue.Level(0) == 0.0f);  // the player does not tire
  REQUIRE(sloppy);
  // Free and clear, it recovers slowly.
  Fatigue rested;
  rested.Reset(2);
  rested.SetLevel(1, 0.5f);
  Proximity clear;
  clear.Reset(2);
  clear.Update(0.0, {Car(0, 0, 0, 30), Car(0, 500, 0, 30)});
  rested.Update(0.0, 10.0, clear);
  REQUIRE(rested.Level(1) < 0.5f);
}

TEST_CASE("Nerves answer pressure by personality, skill and reputation", "[ai_reactions]") {
  const Personality rookie = PersonalityOf(Temperament::kRookie);
  const Personality veteran = PersonalityOf(Temperament::kVeteran);
  // A veteran mostly focuses; a rookie fears or backs down, more so against a strong player.
  const auto vet = Nerves::Weights(veteran, 0.0f, true, 0.5f, 0.0f);
  REQUIRE(vet[0] > vet[1]);
  REQUIRE(vet[3] == 0.0f);  // a confident driver never just lets the player by
  const auto rook = Nerves::Weights(rookie, 0.0f, true, 0.5f, 0.0f);
  REQUIRE(rook[1] > rook[0]);
  REQUIRE(rook[3] > 0.0f);
  REQUIRE(Nerves::Weights(rookie, 0.0f, true, 1.0f, 0.0f)[3] > rook[3]);
  // A clean player gets let through more, a dirty one is feared more.
  REQUIRE(Nerves::Weights(rookie, 0.0f, true, 0.5f, 60.0f)[3] > rook[3]);
  REQUIRE(Nerves::Weights(rookie, 0.0f, true, 0.5f, -60.0f)[1] > rook[1]);
  // Tired drivers lose their focus.
  REQUIRE(Nerves::Weights(veteran, 0.9f, true, 0.5f, 0.0f)[0] < vet[0]);

  // Pressed long enough, a driver answers once, then not again for a while.
  Proximity proximity;
  proximity.Reset(2);
  Fatigue fatigue;
  fatigue.Reset(2);
  Nerves nerves(NervesOptions{}, 9);
  nerves.Reset(2);
  const std::vector<Personality> people = {Personality{}, rookie};
  const std::vector<CarState> cars = {Car(0, 92, 0, 30), Car(0, 100, 0, 30)};
  int answers = 0;
  for (int i = 0; i <= 140; ++i) {  // 14 s
    const double t = i * 0.1;
    proximity.Update(t, cars);
    for (const NerveEvent& event : nerves.Update(t, proximity, fatigue, people, 0.5f, 0.0f)) {
      REQUIRE(event.car == 1);
      REQUIRE(event.by == 0);
      REQUIRE(event.time >= 3.0);
      ++answers;
    }
  }
  REQUIRE(answers <= 1);
  REQUIRE(SettingsFor(Nerve::kBackDown).aggression == 0.0f);
  REQUIRE(SettingsFor(Nerve::kFear).pace < 1.0f);
  REQUIRE(SettingsFor(Nerve::kNone) == DriveSettings{});

  // A confident driver chasing the player may lock in.
  Nerves chasers(NervesOptions{}, 4);
  Proximity chase;
  int locked = 0;
  for (int run = 0; run < 20; ++run) {
    chasers.Reset(2);
    chase.Reset(2);
    for (int i = 0; i <= 60; ++i) {
      const double t = run * 100.0 + i * 0.1;
      chase.Update(t, {Car(0, 100, 0, 30), Car(0, 92, 0, 30)});
      for (const NerveEvent& event :
           chasers.Update(t, chase, fatigue, {Personality{}, veteran}, 0.5f, 0.0f)) {
        locked += event.nerve == Nerve::kLockIn ? 1 : 0;
      }
    }
  }
  REQUIRE(locked > 2);
  REQUIRE(locked < 20);

  // The Director words each answer.
  RaceOrder order;
  order.Update(0.0, TwoCars(0.0f, 5.0f));
  Director director;
  director.Reset(2);
  const auto fear = director.OnNerve(1.0, 1, Cause::kFear, order);
  REQUIRE(fear);
  REQUIRE(fear->emoji == Emoji::kAnxious);
}

TEST_CASE("Giving back a place taken by contact clears the grudge", "[ai_reactions]") {
  RaceOrder order;
  const auto cars = TwoCars(0.0f, 5.0f);
  order.Update(0.0, cars);
  Director director;
  REQUIRE(director.OnContact({0, 1, 10.0, 10.0, 30.0f, 3, 0, 1.0f}, order, cars));
  REQUIRE(director.OnOvertake({11.5, 0, 1}, order)->cause == Cause::kDirtyPass);
  REQUIRE(director.Owed(1, 12.0));
  REQUIRE(director.GrudgeAt(1, 12.0) > 0);
  // The player lets it back by within 10 s.
  const auto thanks = director.OnOvertake({18.0, 1, 0}, order);
  REQUIRE(thanks);
  REQUIRE(thanks->cause == Cause::kGiveBack);
  REQUIRE(thanks->emoji == Emoji::kHandshake);
  REQUIRE(director.GrudgeAt(1, 18.5) == 0);
  REQUIRE_FALSE(director.Owed(1, 18.5));
  const auto conduct = director.TakeConduct();
  REQUIRE(conduct.back().conduct == Conduct::kGiveBack);

  // Kept: after 10 s the grudge grows, said once.
  Director kept;
  REQUIRE(kept.OnContact({0, 1, 10.0, 10.0, 30.0f, 3, 0, 1.0f}, order, cars));
  REQUIRE(kept.OnOvertake({11.5, 0, 1}, order));
  const int before = kept.GrudgeAt(1, 20.0);
  REQUIRE_FALSE(kept.OnNear(20.0, order, TwoCars(0.0f, 80.0f)));
  const auto noted = kept.OnNear(22.0, order, TwoCars(0.0f, 80.0f));
  REQUIRE(noted);
  REQUIRE(noted->cause == Cause::kNoGiveBack);
  REQUIRE(kept.GrudgeAt(1, 22.0) > before);
  REQUIRE_FALSE(kept.OnNear(30.0, order, TwoCars(0.0f, 80.0f)));
  REQUIRE(kept.Wrongs(1) == 3);  // the ram, the dirty pass, the place kept
}

TEST_CASE("Blue flags, defending and the pack", "[ai_reactions]") {
  // Who yields to the lapping player.
  REQUIRE(Racecraft::Yields(PersonalityOf(Temperament::kGentleman)));
  REQUIRE(Racecraft::Yields(PersonalityOf(Temperament::kRookie)));
  REQUIRE_FALSE(Racecraft::Yields(PersonalityOf(Temperament::kHothead)));
  REQUIRE_FALSE(Racecraft::Yields(PersonalityOf(Temperament::kSulker)));
  REQUIRE(SettingsFor(Craft::kYield).aggression == 0.0f);
  REQUIRE(SettingsFor(Craft::kHoldLine).clearance == 0.0f);

  // The player close behind car 1 (a hothead) and car 2 (a gentleman), a lap ahead of both.
  Proximity proximity;
  proximity.Reset(3);
  const std::vector<Personality> people = {Personality{}, PersonalityOf(Temperament::kHothead),
                                           PersonalityOf(Temperament::kGentleman)};
  const std::vector<CarState> cars = {Car(0, 92, 0, 30), Car(0, 100, 0, 30),
                                      Car(40, 300, 0, 30)};
  Racecraft craft(RacecraftOptions{}, 3);
  craft.Reset(3);
  std::vector<CraftEvent> events;
  for (int i = 0; i <= 20; ++i) {
    const double t = i * 0.1;
    proximity.Update(t, cars);
    for (const auto& event : craft.Update(t, proximity, {2.1, 1.2, 1.3}, people, {}, 0.0f)) {
      events.push_back(event);
    }
  }
  REQUIRE(events.size() == 1);
  REQUIRE(events[0].car == 1);
  REQUIRE(events[0].craft == Craft::kHoldLine);
  REQUIRE(craft.Current(1, 5.0) == Craft::kHoldLine);
  REQUIRE(craft.Current(1, 13.0) == Craft::kNone);

  // Defending: more likely when fired up, against a dirty player; less against a clean one.
  // A middling driver: a veteran is near the top already.
  Personality veteran = PersonalityOf(Temperament::kVeteran);
  veteran.confidence = 0.35f;
  veteran.flares = false;
  const float base = Racecraft::DefendChance(veteran, false, true, 0.0f);
  REQUIRE(Racecraft::DefendChance(PersonalityOf(Temperament::kVeteran), false, true, 0.0f) > base);
  REQUIRE(Racecraft::DefendChance(veteran, true, true, 0.0f) > base);
  REQUIRE(Racecraft::DefendChance(veteran, false, true, -80.0f) > base);
  REQUIRE(Racecraft::DefendChance(veteran, false, true, 60.0f) < base);
  {
    Personality timid = veteran;
    timid.confidence = 0.1f;
    REQUIRE(Racecraft::DefendChance(timid, false, true, 0.0f) < base);
  }
  // Chased on the same lap, a driver decides once per cooldown.
  int defended = 0, decided = 0;
  for (int run = 0; run < 40; ++run) {
    Racecraft chase(RacecraftOptions{}, 100 + run);
    Proximity near;
    for (int i = 0; i <= 50; ++i) {
      const double t = i * 0.1;
      near.Update(t, {Car(0, 92, 0, 30), Car(0, 100, 0, 30)});
      for (const auto& event :
           chase.Update(t, near, {1.0, 1.01}, {Personality{}, veteran}, {false, true}, 0.0f)) {
        REQUIRE(event.craft == Craft::kDefend);
        REQUIRE(event.against == 0);
        REQUIRE(event.time >= 1.0);
        ++defended;
      }
    }
    ++decided;
  }
  REQUIRE(defended > 20);  // a fired-up veteran mostly defends
  REQUIRE(defended <= decided);

  // The pack: dirty raced harder, clean given room.
  REQUIRE(PackSettings(-60.0f).aggression == 1.0f);
  REQUIRE(PackSettings(-25.0f).aggression == 0.8f);
  REQUIRE(PackSettings(0.0f) == DriveSettings{});
  REQUIRE(PackSettings(50.0f).clearance == 2.5f);

  // The Director words the player's side of it.
  RaceOrder order;
  order.Update(0.0, TwoCars(0.0f, 5.0f));
  Director director;
  director.Reset(2);
  const auto defend = director.OnCraft(1.0, 1, Cause::kDefend, order);
  REQUIRE(defend);
  REQUIRE(defend->emoji == Emoji::kShield);
  REQUIRE(defend->priority);  // the player is always told
}

TEST_CASE("AI drivers hold grudges against each other and pay them back", "[ai_reactions]") {
  Field field;
  field.Reset(4);
  // Car 2 hits car 1 hard; car 3 bumps car 1 lightly; the player's contacts are not the field's.
  auto events = field.OnContact({1, 2, 10.0, 10.2, 60.0f, 5, 2, 6.0f});
  REQUIRE(events.size() == 1);
  REQUIRE(events[0].moment == FieldMoment::kHardHit);
  REQUIRE(events[0].car == 1);
  REQUIRE(events[0].other == 2);
  REQUIRE(field.Grudge(1, 2, 11.0) == 2.0f);
  REQUIRE(field.Grudge(2, 1, 11.0) == 0.0f);
  REQUIRE(field.OnContact({1, 3, 12.0, 12.1, 5.0f, 1, 3, 2.5f}).empty());
  REQUIRE(field.Grudge(1, 3, 13.0) == 1.0f);
  REQUIRE(field.OnContact({0, 1, 14.0, 14.1, 80.0f, 5, 0, 9.0f}).empty());
  REQUIRE(field.Grudge(1, 0, 15.0) == 0.0f);
  // Shared blame is a racing incident: no grudge.
  REQUIRE(field.OnContact({2, 3, 15.0, 15.1, 80.0f, 5, 2, 9.0f, 0.8f}).empty());
  REQUIRE(field.Grudge(3, 2, 16.0) == 0.0f);
  // Grudges fade a point every 90 s.
  REQUIRE(field.Grudge(1, 2, 101.0) == 1.0f);

  // Car 1 behind car 2, then past it: a payback, the grudge settled.
  Proximity proximity;
  proximity.Reset(4);
  REQUIRE(field.Update(20.0, proximity, {0.5, 0.40, 0.45, 0.2}).empty());
  events = field.Update(21.0, proximity, {0.5, 0.47, 0.45, 0.2});
  REQUIRE(events.size() == 1);
  REQUIRE(events[0].moment == FieldMoment::kPayback);
  REQUIRE(events[0].car == 1);
  REQUIRE(events[0].other == 2);
  REQUIRE(field.Grudge(1, 2, 22.0) == 0.0f);

  // The stricter gates.
  REQUIRE(field.AdmitShown(30.0));
  REQUIRE_FALSE(field.AdmitShown(50.0));
  REQUIRE(field.AdmitShown(61.0));
  REQUIRE(field.AdmitGesture(30.0));
  REQUIRE_FALSE(field.AdmitGesture(33.0));

  std::mt19937 random(1);
  const std::string line = FieldLine(FieldMoment::kHardHit, "M. Collins", random);
  REQUIRE(line.find("M. Collins") != std::string::npos);
}

TEST_CASE("A long clean fight is a fair fight; a touch spoils it", "[ai_reactions]") {
  for (const bool touch : {false, true}) {
    Field field;
    field.Reset(2);
    Proximity proximity;
    proximity.Reset(2);
    std::vector<FieldEvent> events;
    // The player close behind car 1 for 20 s, then gone.
    for (int i = 0; i <= 250; ++i) {
      const double t = i * 0.1;
      const float behind = t <= 20.0 ? 92.0f : 0.0f;
      proximity.Update(t, {Car(0, behind, 0, 30), Car(0, 100, 0, 30)});
      if (touch && i == 50) {
        field.OnContact({0, 1, t, t, 5.0f, 1, 0, 0.5f});
      }
      for (const auto& event : field.Update(t, proximity, {0.5, 0.51})) {
        events.push_back(event);
      }
    }
    if (touch) {
      REQUIRE(events.empty());
    } else {
      REQUIRE(events.size() == 1);
      REQUIRE(events[0].moment == FieldMoment::kFairFight);
      REQUIRE(events[0].car == 1);
      REQUIRE(events[0].other == 0);
    }
  }
  RaceOrder order;
  order.Update(0.0, TwoCars(0.0f, 5.0f));
  Director director;
  director.Reset(2);
  const auto fight = director.OnFairFight(30.0, 1, order);
  REQUIRE(fight);
  REQUIRE(fight->emoji == Emoji::kHandshake);
  REQUIRE(director.TakeConduct().back().conduct == Conduct::kFairFight);
}

TEST_CASE("Radio chatter: now and then, near the player, on topic", "[ai_reactions]") {
  RadioContext fresh;
  // Nothing going on: all good (twice) and the chatter.
  REQUIRE(Radio::Topics(fresh) ==
          std::vector<RadioTopic>{RadioTopic::kGood, RadioTopic::kGood, RadioTopic::kTeam,
                                  RadioTopic::kCar, RadioTopic::kFans, RadioTopic::kBanter,
                                  RadioTopic::kStrategy});
  RadioContext leader;
  leader.position = 1;
  leader.car_count = 12;
  leader.stress = 0.7f;
  leader.rival = true;
  const auto race = Radio::Topics(leader);
  for (const RadioTopic topic : {RadioTopic::kLeading, RadioTopic::kStressed, RadioTopic::kRival}) {
    REQUIRE(std::count(race.begin(), race.end(), topic) == 2);
  }
  REQUIRE(RadioSituation(RadioTopic::kBanter) == "radio.banter");
  RadioContext busy;
  busy.progress = 1.5;
  busy.fatigue = 0.6f;
  busy.catching = true;
  const auto topics = Radio::Topics(busy);
  REQUIRE(std::find(topics.begin(), topics.end(), RadioTopic::kCatching) != topics.end());
  REQUIRE(std::find(topics.begin(), topics.end(), RadioTopic::kTired) != topics.end());
  REQUIRE(std::find(topics.begin(), topics.end(), RadioTopic::kTyres) != topics.end());
  REQUIRE(std::find(topics.begin(), topics.end(), RadioTopic::kGood) == topics.end());

  Radio radio(RadioOptions{}, 7);
  radio.Reset(0.0);
  std::vector<RadioContext> cars(4);
  cars[2].near_player = true;
  std::vector<double> calls;
  for (int i = 0; i <= 3000; ++i) {  // 300 s
    const double t = i * 0.1;
    if (const auto call = radio.Update(t, cars)) {
      REQUIRE(call->car == 2);
      REQUIRE_FALSE(call->text.empty());
      calls.push_back(t);
    }
  }
  REQUIRE(calls.size() >= 3);
  REQUIRE(calls.front() >= 25.0);
  for (size_t i = 1; i < calls.size(); ++i) {
    REQUIRE(calls[i] - calls[i - 1] >= 45.0);
  }
  // Nobody near the player: anyone in the field; nobody at all: silence.
  Radio anyone(RadioOptions{}, 7);
  anyone.Reset(0.0);
  const auto call = anyone.Update(30.0, std::vector<RadioContext>(4));
  REQUIRE(call);
  REQUIRE(call->car >= 1);
  Radio alone(RadioOptions{}, 7);
  alone.Reset(0.0);
  REQUIRE_FALSE(alone.Update(30.0, std::vector<RadioContext>(1)));
}

TEST_CASE("Speed comes from torque: lock-in, focus, fired up, improved rivals", "[ai_reactions]") {
  REQUIRE(SettingsFor(Nerve::kLockIn).torque == 2.0f);
  REQUIRE(SettingsFor(Nerve::kFocus).torque == 1.5f);
  REQUIRE(SettingsFor(Nerve::kFear).torque == 1.0f);
  REQUIRE(SettingsFor(Mood::kFiredUp).torque == 1.6f);
  REQUIRE(ImprovedRivalSettings().torque == 1.3f);
  // Combined they multiply, never past x2.5.
  const DriveSettings both = Combine(ImprovedRivalSettings(), SettingsFor(Nerve::kLockIn));
  REQUIRE(both.torque == 2.5f);
  REQUIRE(std::abs(Combine(ImprovedRivalSettings(), SettingsFor(Nerve::kFocus)).torque - 1.95f) <
          0.001f);
  REQUIRE(Combine(DriveSettings{}, DriveSettings{}).torque == 1.0f);
}

TEST_CASE("The debug view's row and tag show a driver's state", "[ai_reactions]") {
  DebugCar car;
  car.car = 3;
  car.position = 5;
  car.name = "M. Collins";
  car.temperament = "hothead";
  car.confidence = 0.8f;
  car.mood = "fired up";
  car.nerve = "locked in";
  car.craft = "racing";
  car.fatigue = 0.42f;
  car.grudge = 2;
  car.rival = true;
  car.aggression = 1.0f;
  car.torque = 2.0f;
  car.chasing = 0;
  car.distance = 12.0f;
  const std::string row = DebugRow(car);
  REQUIRE(row.find("P5") != std::string::npos);
  REQUIRE(row.find("M. Collins") != std::string::npos);
  REQUIRE(row.find("locked in") != std::string::npos);
  REQUIRE(row.find("RIVAL") != std::string::npos);
  REQUIRE(row.find("trq 2.00") != std::string::npos);
  REQUIRE(row.find("chasing #0") != std::string::npos);
  REQUIRE(row.find("agg 1.00") != std::string::npos);
  REQUIRE(row.find("clr -") != std::string::npos);
  const std::string tag = DebugTag(car);
  REQUIRE(tag == "P5 hothead fired up locked in f0.4 g2 RIVAL t2.0");
  DebugCar calm;
  calm.position = 2;
  calm.temperament = "plain";
  calm.mood = "normal";
  calm.nerve = "steady";
  calm.craft = "racing";
  REQUIRE(DebugTag(calm) == "P2 plain f0.0");
}

TEST_CASE("Stress builds under pressure, settles into focus and can be shaken off",
          "[ai_reactions]") {
  Proximity proximity;
  proximity.Reset(2);
  Fatigue fatigue;
  fatigue.Reset(2);
  StressOptions options;
  options.shake_min = options.shake_max = 1000.0;  // no shaking off in this part
  Stress stress(options, 7);
  stress.Reset(2);
  // Car 1 pressed by the player (8 m behind it) for 20 s: once high, it says so, once.
  double t = 0;
  int high = 0;
  for (; t < 20.0; t += 0.1) {
    proximity.Update(t, {Car(0, 92, 0, 30), Car(0, 100, 0, 30)});
    for (const StressEvent& event : stress.Update(t, 0.1, proximity, fatigue)) {
      REQUIRE(event.kind == StressEventKind::kHigh);
      ++high;
    }
  }
  REQUIRE(high == 1);
  REQUIRE(stress.Level(1) > 0.8f);
  // Free and clear: it falls, and once calm the driver focuses, once.
  int focus = 0;
  for (; t < 120.0; t += 0.1) {  // stress now lingers: it falls slowly
    proximity.Update(t, {Car(0, 0, 0, 30), Car(0, 300, 0, 30)});
    for (const StressEvent& event : stress.Update(t, 0.1, proximity, fatigue)) {
      REQUIRE(event.kind == StressEventKind::kFocus);
      REQUIRE(event.car == 1);
      REQUIRE(event.before > 0.8f);
      ++focus;
    }
  }
  REQUIRE(focus == 1);
  REQUIRE(stress.Level(1) < 0.05f);  // the pressure lingers half a second

  // Shaking it off: due 20 to 60 s after stress turns moderate.
  Stress shaker(StressOptions{}, 3);
  shaker.Reset(2);
  shaker.SetLevel(1, 0.9f);
  std::vector<StressEvent> shakes;
  for (double s = 0; s < 70.0; s += 0.5) {
    proximity.Update(100 + s, {Car(0, 92, 0, 30), Car(0, 100, 0, 30)});  // still pressed
    for (const StressEvent& event : shaker.Update(s, 0.5, proximity, fatigue)) {
      if (event.kind != StressEventKind::kHigh) {  // "stressed out" comes first; not this part
        shakes.push_back(event);
      }
    }
  }
  REQUIRE(!shakes.empty());
  REQUIRE(shakes[0].kind == StressEventKind::kShakeItOff);
  REQUIRE(shakes[0].time >= 20.0);
  REQUIRE(shakes[0].time <= 60.5);
  REQUIRE(shakes[0].after < shakes[0].before * 0.4f);
  REQUIRE(shaker.Boosted(1, shakes[0].time + 1.0));
  REQUIRE(!shaker.Boosted(1, shakes[0].time + 9.0));
  REQUIRE(ShakeItOffSettings().torque > 1.0f);
}

TEST_CASE("The gap clock turns progress into seconds", "[ai_reactions]") {
  GapClock clock;
  // A 100 s lap.
  for (int i = 0; i <= 100; ++i) {
    clock.Update(0.1, i * 0.001);
  }
  REQUIRE(std::abs(clock.Rate() - 0.01) < 1e-6);
  REQUIRE(std::abs(clock.Gap(0.5, 0.48) - 2.0) < 1e-6);   // behind by 2 s
  REQUIRE(std::abs(clock.Gap(0.5, 0.53) + 3.0) < 1e-6);   // ahead by 3 s
}

TEST_CASE("A driver with clear road behind the player may come for them", "[ai_reactions]") {
  Fatigue fatigue;
  fatigue.Reset(3);
  std::vector<Personality> personalities(3, PersonalityOf(Temperament::kVeteran));
  Charge charge(ChargeOptions{}, 5);
  charge.Reset(3);
  // Too close, too far: nothing.
  REQUIRE(charge.Update(0, 2, 0.5, personalities, fatigue).empty());
  REQUIRE(charge.Update(0, 2, 9.0, personalities, fatigue).empty());
  int charges = 0;
  for (double t = 0; t < 400; t += 1.0) {
    for (const ChargeEvent& event : charge.Update(t, 2, 3.0, personalities, fatigue)) {
      REQUIRE(event.car == 2);
      REQUIRE(charge.Active(2, t + 5));
      ++charges;
    }
  }
  // At most one every 30 s, and a confident driver takes most chances.
  REQUIRE(charges >= 5);
  REQUIRE(charges <= 14);
  REQUIRE(Charge::Chance(PersonalityOf(Temperament::kVeteran), 0) >
          Charge::Chance(PersonalityOf(Temperament::kRookie), 0));
  REQUIRE(ChargeSettings(true).torque > ChargeSettings(false).torque);
  REQUIRE(ChargeSettings(false).pace > 1.0f);
}

TEST_CASE("The rubber band pulls the field to the player", "[ai_reactions]") {
  // Any car behind the player gets torque and pace by its gap, in steps, wherever the player is.
  REQUIRE(RubberBand(1, 0.3, false) == DriveSettings{});
  REQUIRE(std::abs(RubberBand(2, 10.0, false).torque - 2.5f) < 1e-5f);
  REQUIRE(std::abs(RubberBand(2, 10.0, false).pace - 1.08f) < 1e-5f);
  REQUIRE(std::abs(RubberBand(3, 2.52, false).torque - 1.9f) < 1e-5f);
  REQUIRE(std::abs(RubberBand(3, 2.52, false).pace - 1.05f) < 1e-5f);
  REQUIRE(std::abs(RubberBand(8, 4.0, false).torque - 2.5f) < 1e-5f);  // player far down the order
  REQUIRE(RubberBand(2, -5.0, false) == DriveSettings{});  // ahead of a top-3 player: nothing
  // Player outside the top 3 and far back: the cars ahead ease off, rivals do not.
  REQUIRE(std::abs(RubberBand(6, -10.0, false).pace - 0.85f) < 1e-5f);
  REQUIRE(RubberBand(6, -2.5, false) == DriveSettings{});  // not far back yet
  REQUIRE(RubberBand(6, -10.0, true) == DriveSettings{});
  REQUIRE(RubberBand(6, -10.0, false, false) == DriveSettings{});  // switched off
  // Combined with a lock-in, the cap is 2.5.
  DriveSettings lock;
  lock.torque = 2.0f;
  REQUIRE(Combine(RubberBand(1, 10.0, false), lock).torque == 2.5f);
}

TEST_CASE("The held skill: the game's range, a floor, the setting and the pace", "[ai_reactions]") {
  // The middle of the range, or the max when far behind the player.
  REQUIRE(std::abs(HeldSkill(0.8f, 0.9f, false, 0.0f, 1.0f, 1.0f) - 0.85f) < 1e-5f);
  REQUIRE(std::abs(HeldSkill(0.8f, 0.9f, true, 0.0f, 1.0f, 1.0f) - 0.9f) < 1e-5f);
  // Never below the floor, before the setting and pace.
  REQUIRE(std::abs(HeldSkill(0.69f, 0.77f, false, 0.8f, 1.0f, 1.0f) - 0.8f) < 1e-5f);
  REQUIRE(std::abs(HeldSkill(0.69f, 0.77f, false, 0.8f, 1.1f, 1.05f) - 0.924f) < 1e-4f);
  // A slow-down still slows a car below the floor.
  REQUIRE(HeldSkill(0.69f, 0.77f, false, 0.8f, 1.0f, 0.85f) < 0.8f);
  // Nonsense from the game falls back to 1; the result stays in 0.3..1.5.
  REQUIRE(HeldSkill(std::nanf(""), 0.9f, false, 0.0f, 1.0f, 1.0f) == 1.0f);
  REQUIRE(HeldSkill(1.0f, 1.0f, false, 0.0f, 1.3f, 1.2f) == 1.5f);
}

TEST_CASE("At most three rivals a race, and their changes are stronger", "[ai_reactions]") {
  RaceRivals rivals;
  REQUIRE(!rivals.Add(0));  // never the player
  REQUIRE(rivals.Add(4));
  REQUIRE(!rivals.Add(4));
  REQUIRE(rivals.Add(7));
  REQUIRE(rivals.Add(9));
  REQUIRE(!rivals.Add(2));
  REQUIRE(rivals.Is(7));
  REQUIRE(!rivals.Is(2));
  DriveSettings fear;
  fear.pace = 0.92f;
  fear.clearance = 1.5f;
  const DriveSettings big = Magnify(fear, 1.5f);
  REQUIRE(big.pace == 0.92f);  // a rival's slow-downs do not grow
  REQUIRE(*big.clearance == 2.25f);
  DriveSettings charge;
  charge.pace = 1.08f;
  REQUIRE(std::abs(Magnify(charge, 1.5f).pace - 1.12f) < 1e-5f);
  DriveSettings lock;
  lock.torque = 2.0f;
  REQUIRE(Magnify(lock, 1.5f).torque == 2.5f);
}

TEST_CASE("Confident drivers defend more", "[ai_reactions]") {
  Personality bold = PersonalityOf(Temperament::kVeteran);
  Personality timid = PersonalityOf(Temperament::kRookie);
  REQUIRE(Racecraft::DefendChance(bold, false, true, 0) -
              Racecraft::DefendChance(timid, false, true, 0) >
          0.5f * (bold.confidence - timid.confidence) + 0.15f);
}

namespace {
std::string ReadRepoFile(const char* relative) {
  const auto path = std::filesystem::path(__FILE__).parent_path().parent_path() / relative;
  std::ifstream in(path, std::ios::binary);
  std::stringstream text;
  text << in.rdbuf();
  return text.str();
}
}  // namespace

TEST_CASE("The lines file reads cleanly and covers every voice", "[ai_reactions]") {
  std::vector<std::string> problems;
  const LineBook book = LineBook::Parse(ReadRepoFile("assets/ai-lines.txt"), &problems);
  REQUIRE(problems.empty());
  REQUIRE(book.LineCount() > 1000);
  // Every situation the mod uses, with enough lines in every voice.
  const char* const kSituations[] = {
      "contact", "rammed", "rammed.hard", "rammed.again", "rammed.count", "touched", "hit",
      "incident", "wall", "pass.clean", "pass.dirty", "pass.grudge", "passed", "payback", "flare",
      "focus", "fear", "backdown", "lockin", "shake", "charge", "defend", "blue.yield",
      "blue.hold", "giveback", "nogiveback", "fairfight", "letby", "start.rival",
      "start.revenge", "rival.new", "field.hit", "field.payback", "radio.tyres", "radio.fuel",
      "radio.catching", "radio.hounded", "radio.tired", "radio.good", "radio.team", "radio.car",
      "radio.fans", "radio.banter", "radio.strategy", "radio.leading", "radio.last",
      "radio.stressed", "radio.rival", "friend.new", "friend.pass", "friend.compliment",
      "friend.letby", "news.grudge", "news.cooled", "news.studied", "news.upgrade", "news.rival",
      "news.friend", "news.over", "news.unfriend", "news.beaten", "news.survived", "news.hot",
      "news.cold"};
  for (const char* situation : kSituations) {
    const std::string name = situation;
    REQUIRE(book.Find(name, Voice::kAny) != nullptr);
    REQUIRE(book.Find(name, Voice::kAny)->size() >= 3);
    for (Voice voice : {Voice::kHothead, Voice::kGentleman, Voice::kRookie, Voice::kVeteran,
                        Voice::kSulker, Voice::kPro, Voice::kAmateur}) {
      REQUIRE(book.Find(name, voice) != nullptr);
      REQUIRE(book.Find(name, voice)->size() >= 2);
    }
  }
  for (const char* gesture : {"gesture.blocked", "gesture.fairfight", "gesture.hit", "gesture.pass"}) {
    REQUIRE(book.Find(gesture, Voice::kAny) != nullptr);
    // Never an emoji alone: every gesture has words.
    REQUIRE(!book.Find(gesture, Voice::kAny)->front().text.empty());
  }
  // Every emoji has its image.
  for (const std::string& emoji : book.Emoji()) {
    const auto image = std::filesystem::path(__FILE__).parent_path().parent_path() / "assets" /
                       "twemoji" / (emoji + ".png");
    REQUIRE(std::filesystem::exists(image));
  }
}

TEST_CASE("Lines come in the speaker's voices and do not repeat in a race", "[ai_reactions]") {
  std::vector<std::string> problems;
  const LineBook book = LineBook::Parse(
      "[greet any]\n1f44b Hi.\n1f44b Hello.\n[greet rookie]\n1f633 Um, hi!\n"
      "[greet rival]\n1f608 You.\n[shrug any]\n1f937 ~\n[bad]\nnot a line\n",
      &problems);
  REQUIRE(problems.size() == 2);  // the section without a voice, and the line under nothing
  REQUIRE(book.Find("shrug", Voice::kAny)->front().text.empty());
  LinePicker picker(book, 11);
  Speaker plain;
  std::set<std::string> said;
  for (int i = 0; i < 2; ++i) {
    said.insert(picker.Pick("greet", plain)->text);
  }
  REQUIRE(said == std::set<std::string>{"Hi.", "Hello."});  // no repeat until all are said
  REQUIRE(picker.Pick("greet", plain).has_value());       // then they start over
  REQUIRE(!picker.Pick("nothing", plain).has_value());
  // A rookie rival: rookie and rival lines come up far more than the plain ones.
  Speaker rookie{Temperament::kRookie, false, false, false, true};
  int narrow = 0;
  for (int i = 0; i < 400; ++i) {
    picker.NewRace();
    const std::string text = picker.Pick("greet", rookie)->text;
    narrow += text == "Um, hi!" || text == "You.";
  }
  REQUIRE(narrow > 300);
  REQUIRE(Fill("Watch it, {name}! That's {n}.", "B. Giese", 3) == "Watch it, B. Giese! That's 3.");
  REQUIRE(Fill("Hi {name}", "", 0) == "Hi you");
}

TEST_CASE("Some drivers are extra-professional, some extra-amateur", "[ai_reactions]") {
  Personality vet = PersonalityOf(Temperament::kVeteran);
  vet.confidence = 0.92f;
  REQUIRE(IsPro(vet));
  vet.confidence = 0.8f;
  REQUIRE(!IsPro(vet));
  Personality rookie = PersonalityOf(Temperament::kRookie);
  rookie.confidence = 0.2f;
  REQUIRE(IsAmateur(rookie));
  REQUIRE(!IsPro(rookie));
  REQUIRE(!IsAmateur(Personality{}));  // a plain driver is neither
  // Across many names, a fair share of each.
  int pros = 0, amateurs = 0;
  for (int i = 0; i < 500; ++i) {
    const Personality p = PersonalityFor("Driver " + std::to_string(i));
    pros += IsPro(p);
    amateurs += IsAmateur(p);
  }
  REQUIRE(pros > 40);
  REQUIRE(amateurs > 40);
}

TEST_CASE("The Director speaks the lines file's words, harder for rivals", "[ai_reactions]") {
  Director director;
  director.Reset(3);
  RaceOrder order;
  order.Reset(3);
  std::vector<std::string> asked;
  director.SetLineSource([&](std::string_view situation, const Personality&, bool rival,
                             int count) -> std::optional<SpokenLine> {
    asked.push_back(std::string(situation) + (rival ? " rival" : ""));
    return SpokenLine{"1f525", std::format("line {}", count)};
  });
  director.Remember(1, 0.0, 0.0f, 0.0f, 3.0f, true, true);
  const auto hello = director.OnStart(1.0, order);
  REQUIRE(hello);
  REQUIRE(hello->text == "line 0");
  REQUIRE(hello->EmojiCode() == "1f525");
  REQUIRE(hello->rival);
  REQUIRE(asked.back() == "start.revenge rival");
  director.SetRaceRival(2, true);
  const auto charge = director.Speak(5.0, 2, order, Cause::kComingForYou, Emoji::kCool,
                                     "fallback", "test", false, "charge");
  REQUIRE(charge);
  REQUIRE(charge->rival);
  REQUIRE(asked.back() == "charge rival");
  // Without a source, the Director's own words.
  Director plain;
  plain.Reset(3);
  const auto own = plain.Speak(5.0, 1, order, Cause::kComingForYou, Emoji::kCool, "fallback",
                               "test", false, "charge");
  REQUIRE(own->text == "fallback");
  REQUIRE(own->EmojiCode() == EmojiCodePoint(Emoji::kCool));
  REQUIRE(SituationFor(Cause::kShakeItOff) == "shake");
}

// E6 steering. The cars drive along +z at 30 m/s, so their left is -x.
namespace {
SteerInput Chased(float chaser_x, float chaser_z, SteerMove want, float chaser_speed = 30.0f) {
  SteerInput input;
  input.car = Car(0, 0, 0, 30);
  input.has_chaser = true;
  input.chaser = Car(chaser_x, chaser_z, 0, chaser_speed);
  input.chaser_index = 0;
  input.want = want;
  input.confidence = 1.0f;
  return input;
}
std::vector<SteerEvent> Run(Steering& steering, const SteerInput& input, double& time,
                            double seconds) {
  std::vector<SteerEvent> all;
  for (int i = 0; i < int(seconds * 60); ++i) {
    time += 1.0 / 60;
    for (SteerEvent& event : steering.Update(time, 1.0 / 60, 1, input)) {
      all.push_back(event);
    }
  }
  return all;
}
}  // namespace

TEST_CASE("Steering measures left and ahead in the car's frame", "[ai_reactions]") {
  const CarState car = Car(0, 0, 0, 30);
  REQUIRE(Steering::Left(car, {-2, 0, 0}) == 2.0f);
  REQUIRE(Steering::Left(car, {2, 0, 0}) == -2.0f);
  REQUIRE(Steering::Ahead(car, {0, 0, -10}) == -10.0f);
}

TEST_CASE("A defender moves across to the chaser's side, at most its limit", "[ai_reactions]") {
  Steering steering;
  steering.Reset(2);
  double time = 0;
  // Chaser 15 m behind, 5 m to the left.
  const auto events = Run(steering, Chased(-5, -15, SteerMove::kBlock), time, 0.5);
  REQUIRE(events.size() == 1);
  REQUIRE(events[0].kind == SteerEvent::Kind::kStart);
  REQUIRE(events[0].move == SteerMove::kBlock);
  REQUIRE(steering.Offset(1) > 1.0f);
  REQUIRE(steering.Offset(1) < 1.25f);  // 2.25 m/s for half a second
  Run(steering, Chased(-5, -15, SteerMove::kBlock), time, 5);
  REQUIRE(std::fabs(steering.Offset(1) - 4.5f) < 1e-3f);  // the limit for a brave driver
}

TEST_CASE("A defender moves faster when the chaser is close, and holds when it is alongside",
          "[ai_reactions]") {
  Steering steering;
  steering.Reset(2);
  double time = 0;
  Run(steering, Chased(2, -6, SteerMove::kBlock), time, 0.5);  // 6 m behind: urgent
  const float urgent = steering.Offset(1);
  REQUIRE(urgent < -1.4f);
  Run(steering, Chased(2, -2, SteerMove::kBlock), time, 1.0);  // a nose alongside
  REQUIRE(steering.Offset(1) == urgent);
}

TEST_CASE("Letting by moves away from the chaser and keeps to that side", "[ai_reactions]") {
  Steering steering;
  steering.Reset(2);
  double time = 0;
  Run(steering, Chased(-1, -10, SteerMove::kAside), time, 3);  // chaser a little left
  REQUIRE(std::fabs(steering.Offset(1) + 2.5f) < 1e-3f);       // to the right
  // The chaser moves to the right as it passes: the car stays right.
  Run(steering, Chased(3, -5, SteerMove::kAside), time, 1);
  REQUIRE(std::fabs(steering.Offset(1) + 2.5f) < 1e-3f);
}

TEST_CASE("A move ends back on the line", "[ai_reactions]") {
  Steering steering;
  steering.Reset(2);
  double time = 0;
  Run(steering, Chased(-5, -15, SteerMove::kBlock), time, 3);
  const auto events = Run(steering, Chased(-5, -15, SteerMove::kNone), time, 3);
  REQUIRE(events.size() == 1);
  REQUIRE(events[0].kind == SteerEvent::Kind::kEnd);
  REQUIRE(events[0].peak > 2.9f);
  REQUIRE(steering.Offset(1) == 0.0f);
  REQUIRE(steering.Move(1) == SteerMove::kNone);
}

TEST_CASE("A chaser far behind is not blocked", "[ai_reactions]") {
  Steering steering;
  steering.Reset(2);
  double time = 0;
  REQUIRE(Run(steering, Chased(-5, -40, SteerMove::kBlock), time, 2).empty());
  REQUIRE(steering.Offset(1) == 0.0f);
}

TEST_CASE("Hard steering shrinks the offset", "[ai_reactions]") {
  Steering steering;
  steering.Reset(2);
  double time = 0;
  SteerInput input = Chased(-5, -15, SteerMove::kBlock);
  Run(steering, input, time, 3);
  input.steer = 0.7f;
  Run(steering, input, time, 1);
  REQUIRE(steering.Offset(1) == 0.0f);
  input.steer = 0.4f;
  Run(steering, input, time, 1);
  REQUIRE(std::fabs(steering.Offset(1) - 2.25f) < 1e-3f);  // half way between 0.2 and 0.6
}

TEST_CASE("A wall hit cancels the move and stops moves for a while", "[ai_reactions]") {
  Steering steering;
  steering.Reset(2);
  double time = 0;
  Run(steering, Chased(-5, -15, SteerMove::kBlock), time, 3);
  const auto cancel = steering.Cancel(time, 1, "wall", true);
  REQUIRE(cancel.size() == 1);
  REQUIRE(cancel[0].kind == SteerEvent::Kind::kCancel);
  REQUIRE(Run(steering, Chased(-5, -15, SteerMove::kBlock), time, 10).empty());
  REQUIRE(steering.Offset(1) == 0.0f);
  const auto again = Run(steering, Chased(-5, -15, SteerMove::kBlock), time, 11);
  REQUIRE(again.size() == 1);
  REQUIRE(again[0].kind == SteerEvent::Kind::kStart);
}

TEST_CASE("Nearly stopped off the line cancels the move", "[ai_reactions]") {
  Steering steering;
  steering.Reset(2);
  double time = 0;
  Run(steering, Chased(-5, -15, SteerMove::kBlock), time, 3);
  SteerInput slow = Chased(-5, -15, SteerMove::kBlock);
  slow.car = Car(0, 0, 0, 8);
  const auto events = Run(steering, slow, time, 0.1);
  REQUIRE(!events.empty());
  REQUIRE(events[0].kind == SteerEvent::Kind::kCancel);
}

TEST_CASE("Rivals block further", "[ai_reactions]") {
  Steering steering;
  steering.Reset(2);
  double time = 0;
  SteerInput input = Chased(-8, -15, SteerMove::kBlock);
  input.magnify = 1.5f;
  Run(steering, input, time, 6);
  REQUIRE(std::fabs(steering.Offset(1) - 6.75f) < 1e-3f);
}

TEST_CASE("Stressed drivers miss braking points, more often the more stressed", "[ai_reactions]") {
  const MistakeOptions options;
  REQUIRE(Mistakes::Chance(0.1f, options) == 0.0f);
  REQUIRE(Mistakes::Chance(0.5f, options) > 0.0f);
  REQUIRE(Mistakes::Chance(0.9f, options) > Mistakes::Chance(0.5f, options));
  // Many braking points at high stress: some late (wide), some early, none calm.
  int late = 0, early = 0, calm = 0;
  for (int run = 0; run < 200; ++run) {
    Mistakes mistakes(options, 10 + run);
    mistakes.Reset(3);
    Mistakes relaxed(options, 10 + run);
    relaxed.Reset(3);
    double t = 0;
    for (int frame = 0; frame < 60; ++frame, t += 0.05) {
      const float brake = frame >= 10 && frame < 40 ? 0.8f : 0.0f;
      if (const auto event = mistakes.Update(t, 1, brake, 0.5f, 0.9f)) {
        (event->kind == MistakeKind::kLate ? late : early)++;
      }
      calm += relaxed.Update(t, 1, brake, 0.5f, 0.05f) ? 1 : 0;
    }
  }
  REQUIRE(late > 0);
  REQUIRE(early > 0);
  REQUIRE(calm == 0);
  REQUIRE(Mistakes(options).EarlySettings().pace < 1.0f);
}

TEST_CASE("Drivers close behind learn corners the player takes faster", "[ai_reactions]") {
  std::vector<Personality> people(3, PersonalityOf(Temperament::kVeteran));
  CornerLearning learning(LearningOptions{}, 5);
  learning.Reset(people);
  int lessons = 0;
  // The player through a corner at 30 m/s; car 1 just behind at 24 m/s, car 2 far behind.
  for (int lap = 0; lap < 5; ++lap) {
    for (int i = 0; i < 100; ++i) {
      const double t = lap * 100.0 + i * 0.1;
      const float frac = 0.5f + i * 0.0001f;
      learning.Player(t, frac, 30.0f, 0.5f);
      if (learning.Car(t + 0.8, 1, frac, 24.0f, 0.5f, 20.0f)) {
        ++lessons;
      }
      learning.Car(t + 0.8, 2, frac, 24.0f, 0.5f, 500.0f);
    }
  }
  REQUIRE(lessons > 0);
  REQUIRE(learning.Gain(1) > 0.0f);
  REQUIRE(learning.Gain(1) <= LearningOptions{}.most + 1e-6f);
  REQUIRE(learning.Gain(2) == 0.0f);
}

TEST_CASE("Every car has a colour, and its name reads on it", "[ai_reactions]") {
  REQUIRE(FallbackColor("Ana Silva", 3) == FallbackColor("Ana Silva", 7));
  REQUIRE(FallbackColor("", 3) != 0u);
  REQUIRE(DarkTextOn(0xFFFFFF));
  REQUIRE(!DarkTextOn(0x101010));
}

TEST_CASE("Friends: the odds follow temperament, the racing and the reputation", "[ai_reactions]") {
  const Personality gentleman = PersonalityOf(Temperament::kGentleman);
  const Personality hothead = PersonalityOf(Temperament::kHothead);
  REQUIRE(FriendChance(gentleman, 0, 0) > FriendChance(hothead, 0, 0));
  REQUIRE(FriendChance(gentleman, 3, 0) > FriendChance(gentleman, 0, 0));
  REQUIRE(FriendChance(gentleman, -3, 0) < FriendChance(gentleman, 0, 0));
  REQUIRE(FriendChance(hothead, 0, 100) > FriendChance(hothead, 0, -100));
  REQUIRE(FriendChance(gentleman, 50, 100) <= 0.95f);
  REQUIRE(FriendChance(hothead, -50, -100) >= 0.05f);
  REQUIRE(FriendYieldChance(gentleman) > FriendYieldChance(hothead));
  const DriveSettings yield = FriendYieldSettings();
  REQUIRE(yield.pace < 1.0f);
  REQUIRE(yield.clearance.has_value());

  RaceFriends friends;
  REQUIRE(friends.Add(3));
  REQUIRE(!friends.Add(3));
  REQUIRE(friends.Full());
  REQUIRE(!friends.Add(0));  // never the player
  REQUIRE(!friends.Add(5));  // one at most
  friends.Remove(3);
  REQUIRE(!friends.Is(3));
  REQUIRE(friends.Add(7));
}

TEST_CASE("Friends are remembered between races, and a friend is not a rival", "[ai_reactions]") {
  std::mt19937 random(5);
  Paddock paddock;
  Paddock::Result ana{"Ana"};
  ana.points = 4.0f;
  ana.friend_chance = 1.0f;
  std::vector<Bond> bonds;
  for (int race = 0; race < 4 && bonds.empty(); ++race) {
    bonds = paddock.Record({ana}, true, random);
  }
  REQUIRE(bonds.size() == 1);
  REQUIRE(bonds[0].kind == BondKind::kNewFriend);
  const DriverRecord* record = paddock.Find("Ana");
  REQUIRE(record);
  REQUIRE(paddock.Friend(*record));
  REQUIRE(!paddock.Rival(*record));
  const Paddock loaded = Paddock::Parse(paddock.Serialize());
  REQUIRE(std::abs(loaded.Find("Ana")->friendship - record->friendship) < 0.01f);
  // Wronged a lot: the friendship is over, and nothing replaces it at once.
  ana.friend_lost = true;
  bonds = paddock.Record({ana}, true, random);
  REQUIRE(bonds.size() == 1);
  REQUIRE(bonds[0].kind == BondKind::kFriendOver);
  REQUIRE(!paddock.Friend(*paddock.Find("Ana")));
  REQUIRE(!paddock.Rival(*paddock.Find("Ana")));
}

TEST_CASE("Player-facing replies are spaced out; contact and crashes always show", "[ai_reactions]") {
  ShowGate::Options options;
  options.spacing = 2.5;
  options.seed = 7;
  ShowGate gate(options);
  REQUIRE(gate.Admit(0.0, false, true, false));
  REQUIRE(gate.Chance(1.0, false, true, false) == 0.0f);  // too soon
  REQUIRE(gate.Chance(1.0, true, true, false) == 0.0f);   // priority too, unless urgent
  REQUIRE(gate.Chance(1.0, false, true, true) == 1.0f);   // the player's contact: always
  REQUIRE(gate.Admit(1.0, false, true, true));
  REQUIRE(gate.Chance(3.0, true, true, false) == 0.0f);   // spaced from the urgent one too
  REQUIRE(gate.Chance(3.6, true, true, false) == 1.0f);
  REQUIRE(gate.Chance(1.5, true, false, false) == 1.0f);  // between other drivers: not spaced

  Reaction hit;
  hit.cause = Cause::kAiHitPlayer;
  REQUIRE(UrgentForPlayer(hit));
  Reaction pass;
  pass.cause = Cause::kCleanPass;
  REQUIRE(!UrgentForPlayer(pass));
  Reaction brush;
  brush.cause = Cause::kContact;
  brush.to_player = false;
  REQUIRE(!UrgentForPlayer(brush));
}

TEST_CASE("A car close by in view gets its emote, held on screen", "[ai_reactions]") {
  const auto camera = *ParseCamera(CameraValues({0, 1, 0}));
  // Just over a metre ahead: the point over its roof is at the top edge of the screen.
  const auto close = PlaceOverCar(camera, {1.2f, 0, 0});
  REQUIRE(close);
  REQUIRE(close->y >= PlaceOptions{}.top_room - 1e-5f);
  REQUIRE(close->size <= PlaceOptions{}.max_size);
  // Just past the side of the screen but its middle still in view: held inside the edge.
  const auto side = PlaceOverCar(camera, {10, 0, -10});
  REQUIRE(side);
  REQUIRE(side->x <= 1.0f - PlaceOptions{}.edge + 1e-5f);
}

TEST_CASE("A faster crash costs more, and a kind word is not followed by a sour one",
          "[ai_reactions]") {
  REQUIRE(Reputation::Change(Conduct::kRam, 5.0f) == Reputation::Change(Conduct::kRam));
  REQUIRE(Reputation::Change(Conduct::kRam, 15.0f) == 3 * Reputation::Change(Conduct::kRam));
  REQUIRE(Reputation::Change(Conduct::kHardRam, 1.0f) == 0.5f * Reputation::Change(Conduct::kHardRam));
  REQUIRE(Warm(Cause::kFriendLetBy));
  REQUIRE(Sour(Cause::kDefend));
  REQUIRE(Sour(Cause::kFocus));
  REQUIRE_FALSE(Sour(Cause::kPlayerRammed));  // contact is always answered
  REQUIRE_FALSE(IdleTalk(Cause::kComingForYou, true));  // anyone may warn the player
}
