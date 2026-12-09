// BSD 3-Clause License: see LICENSE in the repository root.
// The AI reactions mod's words: assets/ai-lines.txt, built into the game. A section is a
// situation and a voice; a line is an emoji (a Twemoji file name) and the words.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ai_reactions_logic.h"

namespace fm4_static_recomp::aireactions {

// Who says it. A driver speaks in every voice that fits them; the narrower voices win more often.
enum class Voice : uint8_t {
  kAny,
  kHothead,
  kGentleman,
  kRookie,
  kVeteran,
  kSulker,
  kPro,      // the extra-professional: dry, over-formal
  kAmateur,  // the extra-amateur: flustered, over-excited
  kRival,    // a rival of the player's: stronger words
  kCount,
};
std::string_view VoiceName(Voice voice);
std::optional<Voice> VoiceNamed(std::string_view name);

struct LineEntry {
  std::string emoji;  // a Twemoji code point, as its file is named
  std::string text;   // empty: a gesture, no words
};

class LineBook {
 public:
  // `problems` gets a line for each thing it could not read.
  static LineBook Parse(std::string_view text, std::vector<std::string>* problems = nullptr);

  const std::vector<LineEntry>* Find(std::string_view situation, Voice voice) const;
  std::set<std::string> Situations() const;
  std::set<std::string> Emoji() const;
  size_t LineCount() const;

 private:
  std::map<std::pair<std::string, Voice>, std::vector<LineEntry>, std::less<>> sections_;
};

// The voices a driver speaks in.
struct Speaker {
  Temperament temperament = Temperament::kVeteran;
  bool plain = true;  // no temperament
  bool pro = false;
  bool amateur = false;
  bool rival = false;
};
Speaker SpeakerFor(const Personality& personality, bool rival);
// The extra-professional: very confident veterans and gentlemen. The extra-amateur: the least
// confident rookies and sulkers.
bool IsPro(const Personality& personality);
bool IsAmateur(const Personality& personality);

// Picks lines so that none comes twice in a race while the situation has others.
class LinePicker {
 public:
  explicit LinePicker(const LineBook& book, uint32_t seed = 0);
  void NewRace() { used_.clear(); }
  // A line for `situation` in one of `speaker`'s voices, weighted to the narrower ones;
  // nullopt when the situation has no lines at all.
  std::optional<LineEntry> Pick(std::string_view situation, const Speaker& speaker);

 private:
  const LineBook* book_;
  std::mt19937 random_;
  std::set<const LineEntry*> used_;
};

// {name}: the other driver; {n}: a count.
std::string Fill(std::string_view text, std::string_view name, int n = 0);

// The lines built into the game, read once.
const LineBook& BuiltInLines();

}  // namespace fm4_static_recomp::aireactions
