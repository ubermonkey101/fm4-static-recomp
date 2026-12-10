// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <array>
#include <string>

#include "ui/hostui/ui_archive.h"

namespace fm4_static_recomp::brand {
namespace detail {
#include "ui/brand_copy_recipe.inc"
}

struct Member {
  std::string_view name;
  uint32_t stock_size, stock_crc, expanded_size, expanded_crc;
  size_t recipe_bytes;
  std::span<const uint8_t> compressed;
  std::string_view extra_source{};
};

inline constexpr Member kMembers[] = {
    {"115_c_buy_mfrselect.bgf", 145774, 0x80ce0a41, 155980, 0xaf59083c, detail::kBrandBGFRecipeBytes, detail::kBrandBGFRecipe},
    {"115_c_buy_mfrselect.bsg", 37569, 0xaa527dac, 41235, 0x4949ee17, detail::kBrandBSGRecipeBytes, detail::kBrandBSGRecipe},
    {"115_c_buy_mfrselect.fbf", 183927, 0x3d5d07fa, 194991, 0xce28121d, detail::kBrandFBFRecipeBytes, detail::kBrandFBFRecipe},
    {"108_c_buy_carselect.bgf", 297693, 0x28f28766, 318183, 0x6fe2244d, detail::kCarBGFRecipeBytes, detail::kCarBGFRecipe},
    {"108_c_buy_carselect.bsg", 74819, 0x48b08fe0, 82817, 0x50bd55e4, detail::kCarBSGRecipeBytes, detail::kCarBSGRecipe},
    {"108_c_buy_carselect.fbf", 427612, 0xe22aa24e, 453844, 0x64f63519, detail::kCarFBFRecipeBytes, detail::kCarFBFRecipe},
    {"123_f_trk_trackselect.bgf", 50649, 0xde55c116, 64983, 0xe735f17e, detail::kTrackBGFRecipeBytes, detail::kTrackBGFRecipe},
    {"123_f_trk_trackselect.bsg", 13966, 0x4d168aea, 18268, 0xef8f8595, detail::kTrackBSGRecipeBytes, detail::kTrackBSGRecipe, "123_f_trk_trackselect.bgf"},
    {"123_f_trk_trackselect.fbf", 79331, 0x83cf504e, 93371, 0x5cbb9641, detail::kTrackFBFRecipeBytes, detail::kTrackFBFRecipe},
    {"122_f_trk_locselect.bgf", 51149, 0x3463fa17, 69953, 0x1de75c97, detail::kEnvironmentBGFRecipeBytes, detail::kEnvironmentBGFRecipe},
    {"122_f_trk_locselect.bsg", 18774, 0xe8b8faf4, 27258, 0x6e573b77, detail::kEnvironmentBSGRecipeBytes, detail::kEnvironmentBSGRecipe, "122_f_trk_locselect.bgf"},
    {"122_f_trk_locselect.fbf", 100245, 0xacd26b2f, 122199, 0x6d9c3da5, detail::kEnvironmentFBFRecipeBytes, detail::kEnvironmentFBFRecipe, "122_f_trk_locselect.bgf"},
    {"527_c_upg_upgrades.bgf", 158735, 0xe86d6df2, 159263, 0x6bfbbea0, detail::kUpgradeBGFRecipeBytes, detail::kUpgradeBGFRecipe},
    {"527_c_upg_upgrades.bsg", 37307, 0xd7397a2f, 37610, 0x84e5b74a, detail::kUpgradeBSGRecipeBytes, detail::kUpgradeBSGRecipe},
    {"527_c_upg_upgrades.fbf", 187308, 0x36e01a5e, 188178, 0xae1d03a4, detail::kUpgradeFBFRecipeBytes, detail::kUpgradeFBFRecipe},
    {"509_c_liv_select.bgf", 35512, 0x33dc97c1, 36040, 0xe1fb445f, detail::kPaintBGFRecipeBytes, detail::kPaintBGFRecipe},
    {"509_c_liv_select.bsg", 11239, 0xa8ed8b6e, 11542, 0xd286641e, detail::kPaintBSGRecipeBytes, detail::kPaintBSGRecipe, "509_c_liv_select.bgf"},
    {"509_c_liv_select.fbf", 61336, 0xe8f8c273, 62206, 0x680c59ac, detail::kPaintFBFRecipeBytes, detail::kPaintFBFRecipe, "509_c_liv_select.bgf"},
};
inline constexpr size_t kWorkshopMemberStart = 12;
using Assets = std::array<std::vector<uint8_t>, std::size(kMembers)>;

inline bool ExpandMembers(const hostui::UiArchive& archive, std::span<const Member> members,
                          std::span<std::vector<uint8_t>> out) {
  for (size_t i = 0; i < members.size(); ++i) {
    const auto& m = members[i];
    auto stock = archive.Read("scenes/ui4/" + std::string(m.name));
    if (!stock || stock->size() != m.stock_size || hostui::Crc32(*stock) != m.stock_crc) return false;
    if (!m.extra_source.empty()) {
      // Some scene members lack byte values needed for their relocated row references.
      auto extra = archive.Read("scenes/ui4/" + std::string(m.extra_source));
      if (!extra) return false;
      stock->insert(stock->end(), extra->begin(), extra->end());
    }
    auto ranges = hostui::DecompressXmem(m.compressed, m.recipe_bytes);
    if (!ranges || ranges->size() % 8) return false;
    const auto word = [](const uint8_t* p) {
      return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
    };
    out[i].reserve(m.expanded_size);
    for (size_t j = 0; j < ranges->size(); j += 8) {
      const auto pos = word(ranges->data() + j), len = word(ranges->data() + j + 4);
      if (pos > stock->size() || len > stock->size() - pos || len > m.expanded_size - out[i].size()) return false;
      out[i].insert(out[i].end(), stock->begin() + pos, stock->begin() + pos + len);
    }
    if (out[i].size() != m.expanded_size || hostui::Crc32(out[i]) != m.expanded_crc) return false;
  }
  return true;
}

inline std::optional<Assets> Expand(const hostui::UiArchive& archive) {
  Assets out;
  const std::span members{kMembers};
  std::span assets{out};
  if (!ExpandMembers(archive, members.first<kWorkshopMemberStart>(), assets.first<kWorkshopMemberStart>())) return {};
  const auto workshop = assets.subspan<kWorkshopMemberStart>();
  if (!ExpandMembers(archive, members.subspan<kWorkshopMemberStart>(), workshop)) {
    for (auto& member : workshop) member.clear();
  }
  return out;
}
}  // namespace fm4_static_recomp::brand
