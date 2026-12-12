// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ai_names.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <unordered_map>
#include <vector>

namespace fm4_static_recomp::aireactions {
namespace {

using enum Temperament;

constexpr DriverAlias kAliases[] = {
    {0x290B, "J.Davis", "Sage", kVeteran},
    {0x288B, "M.Taylor", "Gloom", kSulker},
    {0x280B, "O.Williams", "Duke", kGentleman},
    {0x2B8B, "R.Brown", "Sprout", kRookie},
    {0x2B0B, "M.Miller", "Chief", kVeteran},
    {0x2A8B, "N.Anderson", "Skippy", kRookie},
    {0x2A0B, "O.Jones", "Fury", kHothead},
    {0x2D8B, "J.White", "Blaze", kHothead},
    {0x2D0B, "B.Moore", "Ace", kVeteran},
    {0x9D94, "H.Jackson", "Grudge", kSulker},
    {0x9D14, "T.Smith", "Legend", kVeteran},
    {0x9C94, "E.Thomas", "Havoc", kHothead},
    {0x9C14, "M.Rossi", "Maestro", kVeteran},
    {0x9F94, "P.Muller", "Salty", kSulker},
    {0x9F14, "J.Evans", "Titan", kVeteran},
    {0x9E94, "M.Weber", "Jitters", kRookie},
    {0x9E14, "G.Esposito", "Biscuit", kRookie},
    {0x9994, "S.Johansson", "Riot", kHothead},
    {0x9914, "J.Russo", "Rage", kHothead},
    {0x5D94, "E.Spiers", "Grouch", kSulker},
    {0x5D14, "S.Schmidt", "Pup", kRookie},
    {0x5C94, "F.Martin", "Wobbles", kRookie},
    {0x5C14, "H.Fischer", "Pickle", kRookie},
    {0x5F94, "A.Garcia", "Tadpole", kRookie},
    {0x5F14, "R.Sasaki", "Baron", kGentleman},
    {0x5E94, "A.Takahashi", "Sour", kSulker},
    {0x5E14, "M.Yoshida", "Inferno", kHothead},
    {0x5994, "N.Sato", "Nitro", kHothead},
    {0x5914, "S.Watanabe", "Fuse", kHothead},
    {0x1D94, "K.Kato", "Sterling", kGentleman},
    {0x1D14, "J.Kim", "Surly", kSulker},
    {0x1C94, "M.Nakamura", "Bruiser", kHothead},
    {0x1C14, "T.Tanaka", "Scowl", kSulker},
    {0x1F94, "S.Ito", "Sparky", kRookie},
    {0x1F14, "R.Yamamoto", "Granite", kVeteran},
    {0x1E94, "T.Kobayashi", "Knight", kGentleman},
    {0xD24E, "A. Hartman", "Noble", kGentleman},
    {0xD2CE, "D. Weisman", "Dizzy", kRookie},
    {0xD34E, "N. Sagall", "Menace", kHothead},
    {0xD3CE, "D. Greenawalt", "Peanut", kRookie},
    {0xD04E, "L. Hui", "Earl", kGentleman},
    {0xD0CE, "R. Jones", "Noodle", kRookie},
    {0xD14E, "S. Catlin", "Fumbles", kRookie},
    {0xD1CE, "K. Wolfkill", "Moody", kSulker},
    {0xD64E, "G. Derk", "Mayhem", kHothead},
    {0xD6CE, "C. Guirguis", "Scorch", kHothead},
    {0x924E, "D. Tunnell", "Rampage", kHothead},
    {0x92CE, "K. Leow", "Bitter", kSulker},
    {0x934E, "M. Humphreys", "Torch", kHothead},
    {0x93CE, "J. Spradling", "Hawk", kVeteran},
    {0x904E, "G. Mares", "Marshal", kVeteran},
    {0x90CE, "J. Bodily", "Scooter", kRookie},
    {0x914E, "R. Fulwell", "Bubbles", kRookie},
    {0x91CE, "N. Wiswell", "Savage", kHothead},
    {0x964E, "D. Hoepcke", "Gripe", kSulker},
    {0x96CE, "W. Chen", "Murky", kSulker},
    {0x524E, "M. Collins", "Cub", kRookie},
    {0x52CE, "C. Reed", "Gallant", kGentleman},
    {0x534E, "M. Gomez", "Wrecker", kHothead},
    {0x53CE, "G. Eden", "Brawler", kHothead},
    {0x504E, "R. Hylland", "Rowdy", kHothead},
    {0x50CE, "O. Zborowski", "Captain", kVeteran},
    {0x514E, "H. Klinck", "Hiccup", kRookie},
    {0x51CE, "M. Mulligan", "Waffles", kRookie},
    {0x564E, "T. Newell", "Cranky", kSulker},
    {0x56CE, "D. Angeloff", "Oracle", kVeteran},
    {0x124E, "J. Wendl", "Doodle", kRookie},
    {0x12CE, "P. Beck", "Broody", kSulker},
    {0x134E, "B. Ekberg", "Mope", kSulker},
    {0x13CE, "T. Johnson", "Muffin", kRookie},
    {0x104E, "J. Knoles", "Pyro", kHothead},
    {0x114E, "M. Monson", "Tumble", kRookie},
    {0x11CE, "G. Garcia", "Regent", kGentleman},
    {0x164E, "C. Tector", "Boss", kVeteran},
    {0x16CE, "R. Petrie", "Tempest", kHothead},
    {0xD24F, "D. Aynaga", "Crabby", kSulker},
    {0xD2CF, "K. Haines", "Squeak", kRookie},
    {0xD34F, "N. Holt", "Vandal", kHothead},
    {0xD3CF, "L. Williams", "Kiddo", kRookie},
    {0xD04F, "M. Turnbull", "Suave", kGentleman},
    {0xD0CF, "C. Ross", "Snap", kHothead},
    {0xD14F, "C. Jacobson", "Dapper", kGentleman},
    {0xD1CF, "R. Mathis", "Hammer", kHothead},
    {0xD64F, "P. Bergman", "Sulk", kSulker},
    {0xD6CF, "M. Tamura Sinex", "Wolf", kVeteran},
    {0x924F, "B. Giese", "Fidget", kRookie},
    {0x92CF, "S. Panda", "Petty", kSulker},
    {0x934F, "R. Reich", "Bash", kHothead},
    {0x93CF, "D. Gierok", "Grumpy", kSulker},
    {0x904F, "D. Adent", "Feral", kHothead},
    {0x90CF, "A. Barbour", "Magma", kHothead},
    {0x914F, "B. Feather", "Huffy", kSulker},
    {0x91CF, "G. Rosado", "Pout", kSulker},
    {0x964F, "N. Fajt", "Drizzle", kSulker},
    {0x96CF, "Z. Proffit", "Iron", kVeteran},
    {0x524F, "F. King", "Sensei", kVeteran},
    {0x52CF, "T. Duerr", "Newbie", kRookie},
    {0x534F, "T. Preisner", "Oops", kRookie},
    {0x53CF, "A. Shek", "Rumble", kHothead},
    {0x504F, "D. Caruso", "Steel", kVeteran},
    {0x50CF, "K. Neece", "Giggles", kRookie},
    {0x514F, "R. Yeager", "Sullen", kSulker},
    {0x51CF, "T. Dyshlova", "Honor", kGentleman},
    {0x564F, "M. Wright", "Anchor", kVeteran},
    {0x56CF, "D. Eichorn", "Bishop", kGentleman},
    {0x124F, "J. Taniguchi", "Ruckus", kHothead},
    {0x12CF, "C. Olsen", "Guru", kVeteran},
    {0x134F, "M. deWet", "Frown", kSulker},
    {0x13CF, "Y. Ito", "Chaos", kHothead},
};

}  // namespace

std::span<const DriverAlias> DriverAliases() { return kAliases; }

bool IsDriverNameKey(uint16_t key) {
  static const auto sorted = [] {
    std::vector<uint16_t> keys;
    for (const DriverAlias& alias : kAliases) {
      keys.push_back(alias.key);
    }
    std::ranges::sort(keys);
    return keys;
  }();
  return std::ranges::binary_search(sorted, key);
}

std::optional<std::u16string_view> AliasForText(uint16_t key, std::u16string_view text) {
  // An AI driver's name is an initial, a full stop and a surname, in every language.
  if (text.size() < 4 || text.size() > 24 || text[1] != u'.') {
    return std::nullopt;
  }
  static const auto names = [] {
    std::unordered_map<uint16_t, std::u16string> map;
    for (const DriverAlias& alias : kAliases) {
      map.emplace(alias.key, std::u16string(alias.name.begin(), alias.name.end()));
    }
    return map;
  }();
  const auto found = names.find(key);
  return found == names.end() ? std::nullopt : std::optional<std::u16string_view>(found->second);
}

std::string_view OriginalName(std::string_view name) {
  const auto found = std::ranges::find(kAliases, name, &DriverAlias::name);
  return found == std::end(kAliases) ? name : found->original;
}

}  // namespace fm4_static_recomp::aireactions
