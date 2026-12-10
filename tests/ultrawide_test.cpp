// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <tuple>
#include <vector>

#include "ultrawide.h"
#include "ui/brand_assets.h"
#include "ui/saved_item_mask.h"

TEST_CASE("Returning race HUD widgets have their horizontal anchor before their first measured tick", "[ultrawide][rewind]") {
  using namespace fm4_static_recomp;
  constexpr uint32_t widgets = 0x4009EC49;
  for (const auto [id, stock, direction] : {std::tuple{0x28ABC1BAu, -571.f, -1}, {0x0FB1B76Au, 486.f, 1},
                                             {0x3605E7F3u, 560.f, 1}, {0x5D5BFE9Bu, -471.f, -1},
                                             {0xE11AD1C4u, 501.f, 1}}) {
    for (const auto [scale, extra] : {std::pair{1.3125f, 200.f}, {2.f, 640.f}}) {
      const auto map = RaceHudWidgetMap(widgets, id, scale);
      REQUIRE(map);
      CHECK((*map)(stock) == Catch::Approx(stock + direction * extra));
    }
    CHECK_FALSE(RaceHudWidgetMap(widgets, id, 1.f));
    CHECK_FALSE(RaceHudWidgetMap(widgets, id, .9f));
    CHECK_FALSE(RaceHudWidgetMap(0, id, 2.f));
  }
  CHECK_FALSE(RaceHudWidgetMap(widgets, 0x44982DFEu, 2.f));
}

TEST_CASE("Only the full World Tour setup poster gets two adjoining wide gutters", "[ultrawide][poster]") {
  using namespace fm4_static_recomp;
  const UiBox poster{{-282, 640}, {-257, 361}};
  constexpr std::string_view art = R"(game:\media\ui\textures\ui4\logos\posters\eventbkgd244.xds)";
  CHECK_FALSE(WorldTourPosterWing(art, poster, 1.f, false));
  CHECK_FALSE(WorldTourPosterWing(R"(game:\media\ui\textures\ui4\logos\posters_sm\eventbkgd244.xds)", poster, 2.f, false));
  CHECK_FALSE(WorldTourPosterWing(art, UiBox{{-100, 85}, {0, 123}}, 2.f, false));
  for (const auto [scale, extra] : {std::pair{1.3125f, 200.f}, std::pair{2.f, 640.f}}) {
    const auto left = WorldTourPosterWing(art, poster, scale, false);
    const auto right = WorldTourPosterWing(art, poster, scale, true);
    REQUIRE(left);
    REQUIRE(right);
    CHECK((*left)(-282) == Catch::Approx(-282-extra));
    CHECK((*left)(640) == Catch::Approx(-282));
    CHECK((*right)(-282) == Catch::Approx(640));
    CHECK((*right)(640) == Catch::Approx(640+extra));
  }
}

TEST_CASE("Only wide full-size poster artwork extends right while its left edge stays fixed", "[ultrawide][poster][poster-overlap]") {
  using namespace fm4_static_recomp;
  constexpr std::string_view art = R"(game:\media\ui\textures\ui4\logos\posters\eventbkgd470.xds)";
  for (const float scale : {1.01f, 1.3125f, 2.f}) {
    for (const float slide : {-30.f, 0.f, 45.f}) {
      const UiBox poster{{-282 + slide, 640 + slide}, {-257, 361}};
      const auto map = WorldTourPosterArtworkMap(art, poster, scale);
      REQUIRE(map);
      CHECK((*map)(poster.x.lo) == Catch::Approx(-282 + slide).margin(.001f));
      CHECK((*map)(poster.x.hi) == Catch::Approx(642 + slide).margin(.001f));
      CHECK((*map)(179 + slide) == Catch::Approx(180 + slide).margin(.001f));
      const auto inherited = XMap{1.2f, -45};
      const auto composed = inherited.Then(inherited.Inverted().Then(*map));
      CHECK(composed(poster.x.lo) == Catch::Approx(-282 + slide).margin(.001f));
      CHECK(composed(poster.x.hi) == Catch::Approx(642 + slide).margin(.001f));
    }
  }
  const UiBox poster{{-282, 640}, {-257, 361}};
  for (const float scale : {.9f, 1.f}) CHECK_FALSE(WorldTourPosterArtworkMap(art, poster, scale));
  for (const auto path : {R"(game:\media\ui\textures\ui4\logos\posters_sm\eventbkgd470.xds)",
                          R"(game:\media\ui\textures\ui4\logos\posters\eventbkgd.xds)",
                          R"(game:\media\ui\textures\ui4\logos\posters\eventbkgd470_other.xds)",
                          R"(game:\media\ui\textures\ui4\logos\posters\eventbkgd470.png)"}) {
    CHECK_FALSE(WorldTourPosterArtworkMap(path, poster, 2));
  }
  CHECK_FALSE(WorldTourPosterArtworkMap(art, {{-100, 85}, {0, 123}}, 2));
  CHECK_FALSE(WorldTourPosterArtworkMap(art, {{-282, 642}, {-257, 361}}, 2));
  CHECK_FALSE(WorldTourPosterArtworkMap(art, {{-282, 640}, {-200, 361}}, 2));
}

TEST_CASE("The right poster edge overlaps its gutter without moving either outer fill boundary", "[ultrawide][poster][poster-overlap]") {
  using namespace fm4_static_recomp;
  constexpr std::string_view art = R"(game:\media\ui\textures\ui4\logos\posters\eventbkgd244.xds)";
  for (const auto [scale, extra] : {std::pair{1.01f, 6.4f}, std::pair{1.3125f, 200.f}, std::pair{2.f, 640.f}}) {
    for (const float slide : {-30.f, 0.f, 45.f}) {
      const UiBox enlarged{{-282 + slide, 642 + slide}, {-257, 361}};
      const auto left = WorldTourPosterWing(art, enlarged, scale, false);
      const auto right = WorldTourPosterWing(art, enlarged, scale, true);
      REQUIRE(left);
      REQUIRE(right);
      CHECK((*left)(enlarged.x.lo) == Catch::Approx(-282 + slide - extra).margin(.001f));
      CHECK((*left)(enlarged.x.hi) == Catch::Approx(-282 + slide).margin(.001f));
      CHECK((*right)(enlarged.x.lo) == Catch::Approx(640 + slide).margin(.001f));
      CHECK((*right)(enlarged.x.hi) == Catch::Approx(640 + slide + extra).margin(.001f));
      CHECK(enlarged.x.hi - (*right)(enlarged.x.lo) == Catch::Approx(2).margin(.001f));
    }
  }
}

TEST_CASE("The poster wash averages a widening neighborhood of its own edge and fades outward", "[ultrawide][poster]") {
  using namespace fm4_static_recomp;
  for (const bool right : {false, true}) {
    const float seam = right ? 0.f : 1.f, outer = 1 - seam;
    const auto from_edge = [right](float u) { return 922 * (right ? 1 - u : u); };
    float inner_radius = 0, outer_radius = 0, center = 0;
    for (unsigned i = 0; i < kPosterEdgeSampleCount; ++i) {
      const auto tap = PosterEdgeSample(right, i, 1);
      CHECK(from_edge(tap.u(seam)) >= .499f);
      CHECK(from_edge(tap.u(seam)) < 3);
      CHECK(from_edge(tap.u(outer)) < 18);
      const float mix = tap.opacity_scale * tap.opacity_scale;
      CHECK(mix == Catch::Approx(1.f / (i + 1)));
      inner_radius = std::lerp(inner_radius, std::abs(tap.v_offset(seam)), mix);
      outer_radius = std::lerp(outer_radius, std::abs(tap.v_offset(outer)), mix);
      center = std::lerp(center, tap.v_offset(outer), mix);
    }
    CHECK(.5f + from_edge(PosterShadeU(right)(seam)) == Catch::Approx(0).margin(.0001));
    CHECK(.5f + from_edge(PosterShadeU(right)(outer)) == Catch::Approx(.75f).margin(.0001));
    CHECK(inner_radius * 617 < 4);
    CHECK(outer_radius > 5 * inner_radius);
    CHECK(center == Catch::Approx(0).margin(.00001));
  }
}

TEST_CASE("Poster color transitions soften outward without changing flat colors or the artwork join", "[ultrawide][poster]") {
  using namespace fm4_static_recomp;
  for (const bool right : {false, true}) {
    for (const float distance : {0.f, .5f, 1.f}) {
      CAPTURE(right, distance);
      const float u = right ? distance : 1 - distance;
      float mean_offset = 0, mean_radius = 0, mean_inset = 0, flat = 0;
      for (unsigned i = 0; i < kPosterEdgeSampleCount; ++i) {
        const auto tap = PosterEdgeSample(right, i, 1);
        const float mix = tap.opacity_scale * tap.opacity_scale;
        const float offset = 617 * tap.v_offset(u);
        mean_offset = std::lerp(mean_offset, offset, mix);
        mean_radius = std::lerp(mean_radius, std::abs(offset), mix);
        mean_inset = std::lerp(mean_inset, 922 * (right ? 1 - tap.u(u) : tap.u(u)), mix);
        flat = std::lerp(flat, .65f, mix);
      }
      CHECK(mean_offset == Catch::Approx(0).margin(.0001));
      CHECK(flat == Catch::Approx(.65f));
      CHECK(mean_inset == Catch::Approx(1.5f + 7 * distance).margin(.0001));
      const float shade = PosterShadeU(right)(u);
      CHECK(.5f + 922 * (right ? 1 - shade : shade) == Catch::Approx(.75f * distance).margin(.0001));
      if (distance == 0) CHECK(mean_radius == Catch::Approx(2.984545f).margin(.0001));

      const auto step = [&](float y) {
        float value = 0;
        for (unsigned i = 0; i < kPosterEdgeSampleCount; ++i) {
          const auto tap = PosterEdgeSample(right, i, 1);
          const float sample = std::clamp(.5f + y + 617 * tap.v_offset(u), 0.f, 1.f);
          value = std::lerp(value, sample, tap.opacity_scale * tap.opacity_scale);
        }
        return value;
      };
      CHECK(step(-100) == Catch::Approx(0).margin(.0001));
      CHECK(step(100) == Catch::Approx(1));
      CHECK(step(0) == Catch::Approx(.5f));
      CHECK(step(-12.125f) + step(12.125f) == Catch::Approx(1));
      float low = 100, high = 100;
      for (float y = -100; y <= 100; y += .25f) {
        const float value = step(y);
        if (value >= .125f && low == 100) low = y;
        if (value >= .875f) {
          high = y;
          break;
        }
      }
      const float width = high - low;
      CAPTURE(width);
      if (distance == 0) {
        CHECK(width >= 8);
        CHECK(width <= 12);
      } else if (distance == .5f) {
        CHECK(width >= 43);
        CHECK(width <= 60);
      } else {
        CHECK(width >= 80);
        CHECK(width <= 100);
      }
    }
  }
}

TEST_CASE("Poster fill is a color-preserving convolution of the existing edge field", "[ultrawide][poster][poster-blur]") {
  using namespace fm4_static_recomp;
  constexpr std::array<float, 7> weights{1.f/64, 6.f/64, 15.f/64, 20.f/64, 15.f/64, 6.f/64, 1.f/64};
  const auto image = [](float x, float y, unsigned channel) {
    if (channel == 0) return .65f;
    if (channel == 1) return .4f + .001f * y;
    return .5f + .2f * std::sin(y * .17f + x * .3f);
  };
  for (const bool right : {false, true}) {
    for (const float distance : {0.f, .25f, .5f, 1.f}) {
      for (const float y : {-80.f, 0.f, 31.f}) {
        for (unsigned channel = 0; channel < 3; ++channel) {
          CAPTURE(right, distance, y, channel);
          float expected = 0, actual = 0;
          for (unsigned i = 0; i < 20; ++i) {
            const float quantile = (float(i / 2) + .5f) / 10;
            const float offset = (i % 2 ? -1.f : 1.f) * (1 - std::sqrt(1 - quantile));
            const float inset = .5f + (2 + 14 * distance) * float((i * 7) % 20) / 19;
            const float x = right ? 922 - inset : inset;
            for (int j = 0; j < 7; ++j) {
              expected += weights[j] / 20 * image(x, y + offset * (9 + 75 * distance) + (j - 3) * 32 * distance, channel);
            }
          }
          for (unsigned i = 0; i < kPosterTapCount; ++i) {
            const auto tap = PosterEdgeTap(right, i, 1);
            const float u = right ? distance : 1 - distance;
            actual = std::lerp(actual, image(922 * tap.u(u), y + 617 * tap.v_offset(u), channel),
                               tap.opacity_scale * tap.opacity_scale);
          }
          CHECK(actual == Catch::Approx(expected).margin(.00002));
        }
      }
    }
  }
}

TEST_CASE("The whole poster filter takes one native fade, not one fade per sample", "[ultrawide][poster]") {
  using namespace fm4_static_recomp;
  for (const float opacity : {0.f, .1f, .35f, .6f, .85f, .95f, .99f, 1.f}) {
    const float coverage = opacity * opacity;
    float background = 1.f;
    for (unsigned n = kPosterTapCount; n; --n) {
      const float alpha = opacity * PosterEdgeTap(false, n - 1, opacity).opacity_scale;
      constexpr float weights[] = {1, 6, 15, 20, 15, 6, 1};
      CHECK(background * alpha * alpha == Catch::Approx(coverage * weights[(n - 1) % 7] / 1280).margin(.00001));
      background *= 1 - alpha * alpha;
    }
    CHECK(1 - background == Catch::Approx(coverage).margin(.00001));
    CHECK(background * opacity * PosterBackingOpacityScale(opacity) < .04f);
    CHECK(background * opacity * PosterBackingOpacityScale(opacity) ==
          Catch::Approx((1 - coverage) * std::pow(opacity, 20.f)).margin(.000001));
  }
  CHECK(PosterBackingOpacityScale(1) == 1);
}

TEST_CASE("Saved-item mask extends its outer columns without widening the thumbnail opening", "[ultrawide]") {
  using namespace fm4_static_recomp;
  const auto archive = hostui::UiArchive::Open(std::filesystem::path(FM4_TEST_GAME_ROOT) / "Media/UI.zip");
  if (!archive) SKIP("Disc UI.zip not available");
  auto scene = archive->Read("scenes/ui4/833_i_view_saved.fbf");
  REQUIRE(scene);
  REQUIRE(WidenSavedItemMask(*scene));
  CHECK(hostui::Crc32(*scene) == 0x00208125);
  CHECK_FALSE(WidenSavedItemMask(*scene));
}

TEST_CASE("Viewer photos follow the native slot-to-fullscreen motion on an expanded canvas", "[ultrawide][viewer-photo]") {
  using namespace fm4_static_recomp;
  constexpr auto photo = R"(photo:\sample\image@0123456789user)";
  for (const float scale : {1.f, 1.3125f, 2.f}) {
    for (const float progress : {0.f, .25f, .5f, .8f, .999f, 1.f, .8f, .25f, 0.f}) {
      const float right = 104.f + progress * 536.f;
      const auto map = ProfilePhotoMap(photo, {-right, right}, scale);
      REQUIRE(map);
      const float expected = std::lerp(104.f, 640.f * scale, progress);
      CHECK((*map)(right) == Catch::Approx(expected).margin(.001));
      CHECK((*map)(-right) == Catch::Approx(-expected).margin(.001));
    }
  }
  CHECK_FALSE(ProfilePhotoMap(R"(photo:\image@sample\thumb)", {-107, 107}, 2));
  CHECK_FALSE(ProfilePhotoMap(R"(game:\media\image@sample)", {-640, 640}, 2));
}

TEST_CASE("Badge headings keep the stock right inset and glyph width as their plates scroll", "[ultrawide]") {
  using namespace fm4_static_recomp;
  for (const float edge : {200.f, 640.f}) {
    const auto grid = ProfileRowSpan({-525, 575}, -edge, edge);
    CHECK(grid(-525) == Catch::Approx(-525 - edge));
    CHECK(grid(575) == Catch::Approx(575 + edge));
    for (const float end : {575.f, 355.f, -85.f, -510.f, 757.6f}) {
      for (const float width : {48.f, 127.f}) {
        const XSpan ink{grid(end - 14 - width), grid(end - 14)};
        const auto map = BadgeCaptionMap(grid.scale, grid(end - 14));
        CHECK(map(ink.hi) - map(ink.lo) == Catch::Approx(width).margin(.001));
        CHECK(grid(end) - map(ink.hi) == Catch::Approx(14).margin(.001));
      }
    }
  }
}

TEST_CASE("Profile keeps its sidebar and footer together while the preview and stats stay proportional", "[ultrawide]") {
  using fm4_static_recomp::ProfileGroupMap;
  CHECK(ProfileGroupMap(4, 3, -38, 2).offset == -640);
  CHECK(ProfileGroupMap(4, -535, 310, 2).offset == -640);
  CHECK(ProfileGroupMap(4, -640, 360, 2).offset == -640);
  CHECK(ProfileGroupMap(4, 640, -293, 2).offset == 640);
  CHECK(ProfileGroupMap(4, 254, 0, 2).offset == ProfileGroupMap(4, -640, 360, 2).offset);
  CHECK(ProfileGroupMap(4, 635, -293, 2).offset == 640);
  CHECK(ProfileGroupMap(5, 554, -376, 2).offset == 640);
  CHECK(ProfileGroupMap(4, 215, 385, 2).offset == 320);
  CHECK(ProfileGroupMap(4, 357, 136, 2).identity());
  CHECK(ProfileGroupMap(5, 3, -38, 2).identity());
  CHECK(ProfileGroupMap(4, -640, 360, 1).identity());
  using fm4_static_recomp::ProfileStatMap;
  CHECK(ProfileStatMap(5, 5, -629, -303, 2).offset == -640);
  CHECK(ProfileStatMap(5, 5, -428, -278, 2).offset == ProfileStatMap(5, 2, -85.5f, -155.5f, 2).offset);
  CHECK(ProfileStatMap(5, 5, -208, -303, 2).offset == ProfileStatMap(5, 2, 134.5f, -155.5f, 2).offset);
  CHECK(ProfileStatMap(4, 1, 372, -140, 2).offset == ProfileStatMap(5, 2, 349.5f, -155.5f, 2).offset);
  CHECK(ProfileStatMap(6, 2, -993.5f, -59, 2).offset == ProfileStatMap(5, 2, -85.5f, -155.5f, 2).offset);
  CHECK(ProfileStatMap(6, 2, -1092, -58, 2).offset < ProfileStatMap(6, 2, -993.5f, -59, 2).offset);
  CHECK(ProfileStatMap(5, 5, -208, -303, 1).identity());
  for (const float scale : {1.f, 1.3125f, 2.f}) {
    const float left = -(scale - 1) * 640;
    CHECK(ProfileGroupMap(4, -525, 84, scale).offset == left);
    CHECK(ProfileGroupMap(4, -525, 186, scale).offset == left);
    CHECK(ProfileStatMap(5, 5, -266, 168, scale).offset == left);
    CHECK(ProfileStatMap(9, 5, -204, -1, scale).offset == left);
    CHECK(ProfileStatMap(9, 5, 285, -1, scale).offset == -left);
  }
}

TEST_CASE("Profile detail panes keep their stock inset and Affinity preserves earned XP", "[ultrawide][profile-pane]") {
  using namespace fm4_static_recomp;
  for (const float scale : {1.f, 1.3125f, 2.f}) {
    const float right = 640 * scale;
    CHECK(right - ProfileGroupMap(4, 378, 309, scale)(369) == 271);
    CHECK(right - ProfileGroupMap(6, 372, 97, scale)(370) == 270);
    CHECK(right - ProfileStatMap(5, 5, 370, 168, scale)(370) == 270);
    CHECK(right - ProfileStatMap(9, 5, 285, -1, scale)(224) == 416);
    for (const float header : {222.f, 223.f}) {
      CHECK(ProfileStatMap(5, 5, header, 168, scale).offset == ProfileStatMap(9, 5, 285, -1, scale).offset);
    }
    const auto bar = ProfileStatMap(10, 1, 336, -17, scale);
    CHECK(bar(40) == Catch::Approx(40));
    CHECK(right - bar(308) == Catch::Approx(332));
    CHECK((bar(174) - 40) / (right - 332 - 40) == Catch::Approx(0.5f));
  }
}

TEST_CASE("Picker expansion reconstructs the verified scene trios together", "[ultrawide]") {
  using namespace fm4_static_recomp;
  const auto archive = hostui::UiArchive::Open(std::filesystem::path(FM4_TEST_GAME_ROOT) / "Media/UI.zip");
  if (!archive) SKIP("Disc UI.zip not available");
  const auto stock = archive->Read("scenes/ui4/115_c_buy_mfrselect.bgf");
  REQUIRE(stock);
  const auto assets = brand::Expand(*archive);
  if (hostui::Crc32(*stock) == 0x80ce0a41) {
    REQUIRE(assets);
    REQUIRE(assets->size() == 18);
    CHECK(hostui::Crc32((*assets)[0]) == 0xaf59083c);
    CHECK(hostui::Crc32((*assets)[1]) == 0x4949ee17);
    CHECK(hostui::Crc32((*assets)[2]) == 0xce28121d);
    CHECK(hostui::Crc32((*assets)[3]) == 0x6fe2244d);
    CHECK(hostui::Crc32((*assets)[4]) == 0x50bd55e4);
    CHECK(hostui::Crc32((*assets)[5]) == 0x64f63519);
    CHECK(hostui::Crc32((*assets)[6]) == 0xe735f17e);
    CHECK(hostui::Crc32((*assets)[7]) == 0xef8f8595);
    CHECK(hostui::Crc32((*assets)[8]) == 0x5cbb9641);
    CHECK(hostui::Crc32((*assets)[9]) == 0x1de75c97);
    CHECK(hostui::Crc32((*assets)[10]) == 0x6e573b77);
    CHECK(hostui::Crc32((*assets)[11]) == 0x6d9c3da5);
    const auto shop = archive->Read("scenes/ui4/527_c_upg_upgrades.bgf");
    const auto paint = archive->Read("scenes/ui4/509_c_liv_select.bgf");
    if (shop && paint && hostui::Crc32(*shop) == 0xe86d6df2 && hostui::Crc32(*paint) == 0x33dc97c1) {
      CHECK(hostui::Crc32((*assets)[12]) == 0x6bfbbea0);
      CHECK(hostui::Crc32((*assets)[13]) == 0x84e5b74a);
      CHECK(hostui::Crc32((*assets)[14]) == 0xae1d03a4);
      CHECK(hostui::Crc32((*assets)[15]) == 0xe1fb445f);
      CHECK(hostui::Crc32((*assets)[16]) == 0xd286641e);
      CHECK(hostui::Crc32((*assets)[17]) == 0x680c59ac);
    } else {
      CHECK(std::ranges::all_of(std::span(*assets).subspan(12), [](const auto& member) { return member.empty(); }));
    }
  } else {
    CHECK_FALSE(assets);
  }
}

TEST_CASE("Tune Setup keeps the rail, sliders and description on their own anchors", "[ultrawide]") {
  using fm4_static_recomp::TuneSetupMap;
  for (float scale : {1.3125f, 2.f}) {
    const float edge = (scale - 1) * 640;
    CHECK(TuneSetupMap(4, 1, 252, 192, scale).value().offset == edge);
    CHECK(TuneSetupMap(5, 2, -517, 1, scale).value().offset == -edge);
    CHECK(TuneSetupMap(5, 2, 58.5f, -359, scale).value().offset == -edge);
    const auto line = TuneSetupMap(7, 2, 363.5f, -0.5f, scale).value();
    CHECK(line(-523) == Catch::Approx(-523 - edge));
    CHECK(line(204) == Catch::Approx(204));
  }
  CHECK_FALSE(TuneSetupMap(4, 1, 252, 192, 1));
  CHECK_FALSE(TuneSetupMap(7, 2, 302.5f, 22, 2));
}

TEST_CASE("Each frontend showroom selects only its fullscreen background control", "[ultrawide]") {
  using fm4_static_recomp::FrontendShowroomControl;
  CHECK(FrontendShowroomControl(2, 15, 101) == 101);
  CHECK(FrontendShowroomControl(2, 3, 101) == 0);
  CHECK(FrontendShowroomControl(5, 15, 101) == 0);
  CHECK(FrontendShowroomControl(5, 7, 101) == 101);
  CHECK(FrontendShowroomControl(5, 3, 101) == 0);
  CHECK(FrontendShowroomControl(10, 0, 101) == 101);
  CHECK(FrontendShowroomControl(0, 0, 101) == 0);
  CHECK(FrontendShowroomControl(10, 7, 101) == 0);
  CHECK(FrontendShowroomControl(12, 9, 101) == 101);
  CHECK(FrontendShowroomControl(12, 10, 101) == 101);
  CHECK(FrontendShowroomControl(12, 3, 101) == 0);
  CHECK(FrontendShowroomControl(13, 0, 101) == 101);
  CHECK(FrontendShowroomControl(13, 1, 101) == 0);
  CHECK(FrontendShowroomControl(14, 1, 101) == 101);
  CHECK(FrontendShowroomControl(15, 3, 101) == 0);
  CHECK(FrontendShowroomControl(11, 6, 101) == 101);
  CHECK(FrontendShowroomControl(11, 3, 101) == 0);
  CHECK(FrontendShowroomControl(7, 7, 101) == 0);
}

TEST_CASE("Paint Back projects the outgoing car until its parent replaces the view", "[ultrawide]") {
  fm4_static_recomp::PaintExitView view;
  for (const auto [from, to] : {std::pair{9u, 3u}, std::pair{9u, 0u}, std::pair{10u, 0u}}) {
    view.SetBackground(12, from, to, 101);
    CHECK_FALSE(view.Submit(102, 0, 0, 1280, 719, 0));
    CHECK_FALSE(view.Submit(101, 0, 1, 1280, 719, 0));
    CHECK_FALSE(view.Submit(101, 0, 0, 1280, 719, 1));
    CHECK_FALSE(view.Submit(101, 0, 0, 512, 512, 0));
    CHECK(view.Submit(101, 0, 0, 1280, 719, 0));
    CHECK_FALSE(view.Submit(101, 0, 0, 1280, 720, 0));
    CHECK_FALSE(view.Submit(101, 0, 0, 1280, 719, 0));
  }
  view.SetBackground(12, 9, 3, 101);
  view.SetBackground(12, 3, 0, 101);
  CHECK_FALSE(view.Submit(101, 0, 0, 1280, 719, 0));
  view.SetBackground(5, 9, 3, 101);
  CHECK_FALSE(view.Submit(101, 0, 0, 1280, 719, 0));
}

TEST_CASE("Workshop previews retain the rail and stats margins without moving the selected part", "[ultrawide]") {
  using namespace fm4_static_recomp;
  const UiBox mask{{-525, 640}, {-286, 360}};
  CHECK_FALSE(UpgradeMaskMap(mask, 1));
  CHECK_FALSE(UpgradeMaskMap({{-525, 640}, {-361, 361}}, 2));
  for (float scale : {1.3125f, 2.f}) {
    const auto mask_map = UpgradeMaskMap(mask, scale);
    REQUIRE(mask_map);
    const float edge = (scale - 1) * 640;
    CHECK((*mask_map)(-525) == Catch::Approx(-525 - edge));
    CHECK((*mask_map)(355) == Catch::Approx(355 + edge));
    CHECK((*mask_map)(640) >= 640 + edge);
  }
  CHECK(UpgradePreviewViewport(1) == PixelSpan{115, 880});
  CHECK(UpgradePreviewViewport(1.3125f) == PixelSpan{88, 975});
  CHECK(UpgradePreviewViewport(2) == PixelSpan{58, 1079});
  REQUIRE(WorkshopPickerMap(7, 2, 440, -156.5f, 2));
  const auto map = *WorkshopPickerMap(7, 2, 440, -156.5f, 2);
  CHECK(map(-525) == Catch::Approx(-1165));
  CHECK(map(355) == Catch::Approx(995));
  CHECK(WorkshopPickerMap(6, 1, 881, 0, 2)->offset == 640);
  CHECK(WorkshopPickerMap(4, 1, 25, -189, 2)->identity());
  CHECK_FALSE(WorkshopPickerMap(6, 2, 440, -152, 2));
}

TEST_CASE("Upgrade grid strokes cover two raster samples without moving their centers", "[ultrawide]") {
  using namespace fm4_static_recomp;
  const UiBox stroke{{-212.75f, -211.5f}, {-66.625f, 139.625f}};
  CHECK_FALSE(UpgradeGridStrokeMap(stroke, 1));
  for (float scale : {1.3125f, 2.f}) {
    const auto map = UpgradeGridStrokeMap(stroke, scale);
    REQUIRE(map);
    CHECK((*map)(-212.125f) == Catch::Approx(-212.125f));
    CHECK(((*map)(stroke.x.hi) - (*map)(stroke.x.lo)) / scale == Catch::Approx(2.f));
  }
  CHECK_FALSE(UpgradeGridStrokeMap({{-304, -299}, stroke.y}, 2));
}

TEST_CASE("Upgrade end backings cover the strip throughout a one-slot scroll", "[ultrawide]") {
  using namespace fm4_static_recomp;
  for (float scale : {1.f, 1.3125f, 2.f}) {
    for (float offset : {-220.f, -136.17f, 0.f, 57.53f, 220.f}) {
      for (bool left : {true, false}) {
        const float lo = (left ? -965.f : 795.f) + offset;
        const UiBox box{{lo, lo + 220}, {-250,-127}};
        const auto map = UpgradeEndBackingMap(box, left, scale).value_or(XMap{});
        const float inside = left ? box.x.hi : box.x.lo;
        CHECK(map(inside) == Catch::Approx(inside));
        if (left) CHECK(map(box.x.lo) <= 115 - 640 * scale + 0.01f);
        else CHECK(map(box.x.hi) >= 640 * scale - 0.01f);
      }
    }
  }
}

TEST_CASE("Autovista keeps off-centre thumbnails and locks but not the strip backing on the row", "[ultrawide]") {
  using fm4_static_recomp::IsAutovistaTile;
  CHECK(IsAutovistaTile({{905, 1125}, {-250, -127}}));
  CHECK(IsAutovistaTile({{-840, -816}, {-215, -185}}));
  CHECK_FALSE(IsAutovistaTile({{-525, 640}, {-250, -127}}));
  CHECK_FALSE(IsAutovistaTile({{905, 1125}, {-126, 189}}));
}

TEST_CASE("Autovista anchors its sidebar and controls without moving world overlays", "[ultrawide]") {
  using fm4_static_recomp::AutovistaGroupMap;
  CHECK(AutovistaGroupMap(4, -535, 180, 2)(0) == -640);
  CHECK(AutovistaGroupMap(6, 558, 46, 2)(0) == 640);
  CHECK(AutovistaGroupMap(4, 0, -359, 0.9f)(0) == Catch::Approx(-40));
  CHECK(AutovistaGroupMap(5, 409, -213, 2).identity());
  CHECK(AutovistaGroupMap(4, -535, 180, 1).identity());
}

TEST_CASE("A showroom aspect applies only to its own fullscreen camera slot", "[ultrawide]") {
  using fm4_static_recomp::IsShowroomAspectSlot;
  CHECK(IsShowroomAspectSlot(101, 101, 0, 0, 1280, 720, 0));
  CHECK_FALSE(IsShowroomAspectSlot(0, 0, 0, 0, 1280, 720, 0));
  CHECK_FALSE(IsShowroomAspectSlot(101, 102, 0, 0, 1280, 720, 0));
  CHECK_FALSE(IsShowroomAspectSlot(101, 101, 0, 0, 512, 512, 0));
  CHECK_FALSE(IsShowroomAspectSlot(101, 101, 1, 0, 1280, 720, 0));
  CHECK_FALSE(IsShowroomAspectSlot(101, 101, 0, 1, 1280, 720, 0));
  CHECK_FALSE(IsShowroomAspectSlot(101, 101, 0, 0, 1280, 720, 1));
}

using fm4_static_recomp::PixelSpan;
using fm4_static_recomp::PlaceUiSiblings;
using fm4_static_recomp::PlaceUiViewportX;
using fm4_static_recomp::TextSpan;
using fm4_static_recomp::UiPlacement;
using fm4_static_recomp::UiPlacementMap;
using fm4_static_recomp::UiSibling;
using fm4_static_recomp::UltrawideOutputsFor;
using fm4_static_recomp::UltrawideScale;
using fm4_static_recomp::VertPlusFov;
using fm4_static_recomp::XMap;
using fm4_static_recomp::XSpan;
using fm4_static_recomp::WideViewSwitch;

TEST_CASE("Color Select presents wide before its first camera frame", "[ultrawide]") {
  fm4_static_recomp::ShowroomOpening opening;
  CHECK_FALSE(opening.Tick(0, 0));
  CHECK(opening.Tick(123, 0));
  CHECK(opening.Tick(123, 42));
  CHECK_FALSE(opening.Tick(123, 123));
  CHECK_FALSE(opening.Tick(123, 0));
  CHECK_FALSE(opening.Tick(0, 123));
  CHECK(opening.Tick(123, 0));
  CHECK_FALSE(opening.Tick(0, 0));
}

TEST_CASE("Only the full picker fade covers the canvas before sibling bounds are known", "[ultrawide]") {
  using fm4_static_recomp::IsFullPickerFade;
  CHECK(IsFullPickerFade({{-640, 640}, {-361, 361}}));
  CHECK_FALSE(IsFullPickerFade({{-525, 640}, {-361, 361}}));
  CHECK_FALSE(IsFullPickerFade({{-640, 640}, {-250, -127}}));
}

TEST_CASE("The title backdrop fills the window without stretching the car, prompt or menu tiles", "[ultrawide]") {
  using fm4_static_recomp::SplashQuadMap;
  for (float scale : {1.0f, 1.3125f, 2.0f}) {
    const auto backdrop = SplashQuadMap({{-640, 640}, {-361, 361}}, scale);
    CHECK(backdrop(640) == Catch::Approx(640 * scale));
    const auto car = SplashQuadMap({{-9.5f, 639.5f}, {-360, 360}}, scale);
    CHECK(car.scale == 1.0f);
    CHECK(car(639.5f) == Catch::Approx(640 * scale - 0.5f));
    CHECK(SplashQuadMap({{-640, -550}, {-239, -237}}, scale).identity());
    for (float start : {-294.0f, -270.0f}) {
      const fm4_static_recomp::UiBox box{{start, start + 1280}, {-239, -237}};
      CHECK(SplashQuadMap(box, scale).identity());
      const auto rail = fm4_static_recomp::SplashRailDrawMap(box, scale);
      CHECK(rail(start) == Catch::Approx(start));
      if (scale == 1.0f) CHECK(rail.identity());
      else CHECK(rail(start + 1280) < car(305));
    }
    const auto map = fm4_static_recomp::SplashWorldMap(scale);
    CHECK(map(-640) == Catch::Approx(-640 * scale));
    CHECK(map(640) >= 640 * scale);
    if (scale > 1.0f) CHECK(map(-128) > backdrop(-128));
    const auto inset = fm4_static_recomp::SplashImageTextureMap();
    CHECK(inset(0) > 0);
    CHECK(inset(1) == Catch::Approx(1));
    CHECK(SplashQuadMap({{-465, -217}, {-235, 137}}, scale).identity());
  }
}

TEST_CASE("World Tour title and progress stay together through the rail animation", "[ultrawide]") {
  using fm4_static_recomp::IsWorldTourTitleRail;
  CHECK(IsWorldTourTitleRail(6, 360, -640, 0));
  CHECK_FALSE(IsWorldTourTitleRail(5, 360, -640, 0));
  CHECK_FALSE(IsWorldTourTitleRail(6, 360, 0, 0));
  CHECK_FALSE(IsWorldTourTitleRail(6, -68, -640, 0));
}

TEST_CASE("World Tour setup keeps the outgoing satellite image at chooser proportions", "[ultrawide][tour-transition]") {
  using namespace fm4_static_recomp;
  constexpr auto satellite = R"(game:\media\ui\textures\ui4\world_tour\sat_images\infin\01a_260.xds)";
  const UiBox image{{-1942, 1892}, {-1187.5f, 1279.5f}};
  for (const float scale : {1.f, 1.3125f, 2.f}) {
    const auto map = WorldTourSetupMap(satellite, image, scale).value_or(UiPlacementMap(UiPlacement::kStretch, image.x, scale));
    CHECK(map(-1942) == Catch::Approx(-1942));
    CHECK(map(1892) == Catch::Approx(1892));
  }
  CHECK_FALSE(WorldTourSetupMap(R"(game:\media\ui\textures\ui4\world_tour\wt_vignette.xds)", image, 2));
}

TEST_CASE("The World Tour setup shadow retains its stock gap to the menu instead of following the poster", "[ultrawide][tour-shadow]") {
  using namespace fm4_static_recomp;
  constexpr auto shadow = R"(game:\media\ui\textures\ui4\common\title_gradient.xds)";
  for (const auto [scale, extra] : {std::pair{1.f, 0.f}, {1.00625f, 4.f}, {1.3125f, 200.f}, {1.5f, 320.f}, {2.f, 640.f}}) {
    for (const float slide : {0.f, 137.f, -64.f}) {
      const UiBox box{{-279 + slide, -261 + slide}, {-360, 362}};
      const auto target = WorldTourSetupMap(shadow, box, scale);
      CAPTURE(scale, slide);
      CHECK(target.has_value());
      const auto map = target.value_or(XMap{});
      CHECK(map(box.x.lo) == Catch::Approx(-279 + slide - extra));
      CHECK(map(box.x.hi) == Catch::Approx(-261 + slide - extra));
      CHECK(map(box.x.lo) - (-285 + slide - extra) == Catch::Approx(6));
      CHECK(map(box.x.hi) - map(box.x.lo) == Catch::Approx(18));
      for (const XMap inherited : {XMap{}, XMap{1, 200}, XMap{1, -200}, XMap{1.3125f, 33}}) {
        const auto own = inherited.Inverted().Then(map);
        CHECK(own(inherited(box.x.lo)) == Catch::Approx(-279 + slide - extra));
        CHECK(own(inherited(box.x.hi)) == Catch::Approx(-261 + slide - extra));
      }
    }
  }
  CHECK_FALSE(WorldTourSetupMap(shadow, {{-279, -261}, {-257, 361}}, 2));
  CHECK_FALSE(WorldTourSetupMap(shadow, {{-279, -243}, {-360, 362}}, 2));
  CHECK_FALSE(WorldTourSetupMap(R"(game:\media\ui\textures\ui4\splash\menu_gradient.xds)", {{-279, -261}, {-360, 362}}, 2));
  CHECK_FALSE(WorldTourSetupMap(R"(game:\media\ui\textures\ui4\logos\posters\eventbkgd470.xds)", {{-282, 640}, {-257, 361}}, 2));
}

TEST_CASE("World Tour Back covers both edges before the returning chooser is recognized", "[ultrawide][tour-transition]") {
  using namespace fm4_static_recomp;
  const UiBox fade{{-642, 642}, {-362, 362}};
  for (const float scale : {1.f, 1.3125f, 2.f}) {
    const auto map = WorldTourSetupMap({}, fade, scale).value_or(XMap{});
    CHECK(map(-642) <= -640 * scale);
    CHECK(map(642) >= 640 * scale);
  }
  CHECK_FALSE(WorldTourSetupMap("poster.xds", fade, 2));
  CHECK_FALSE(WorldTourSetupMap({}, {{-640, 640}, {-360, 360}}, 2));
}

TEST_CASE("World Tour fades the whole map and keeps chooser content at native size", "[ultrawide]") {
  using fm4_static_recomp::WorldTourNodeMap;
  for (float scale : {1.f, 1.3125f, 2.f}) {
    const float edge = 640 * (scale - 1);
    const auto fade = WorldTourNodeMap(6, 2, 0, 0, 0, {{-642, 642}, {-362, 362}}, scale);
    CHECK(fade(-642) <= -640 * scale);
    CHECK(fade(642) >= 640 * scale);
    for (const float x : {1800.f, 640.f}) {
      const auto carousel = WorldTourNodeMap(5, 1, x, -87, 0, {}, scale);
      CHECK(carousel(-521.5f) == -521.5f - edge);
      CHECK(carousel(35.5f) - carousel(-521.5f) == 557);
    }
    CHECK(WorldTourNodeMap(5, 1, 3, 0, 100, {}, scale)(-523) == -523 - edge);
    CHECK(WorldTourNodeMap(5, 1, 640, -293, 25, {}, scale)(-517) == -517 - edge);
    CHECK(WorldTourNodeMap(5, 1, 387, 133, 0, {}, scale)(575) == 575 + edge);
    CHECK(WorldTourNodeMap(7, 1, 1199, -313, 40, {}, scale)(559) == 559 + edge);
    CHECK(WorldTourNodeMap(7, 2, 574, -292.5f, 1, {{-706, 574}, {-293, -292}}, scale)(574) == 574 + edge);
    CHECK(WorldTourNodeMap(8, 2, 0, 0, 304, {{-818.5f, 818.5f}, {-460.5f, 460.5f}}, scale).identity());
  }
}

TEST_CASE("Calendar and details use their columns without stretching tiles or poster", "[ultrawide]") {
  using fm4_static_recomp::CareerEventMap;
  for (float scale : {1.0f, 1.3125f, 2.0f}) {
    const float extra = 640 * (scale - 1);
    const auto grid = CareerEventMap(4, 1, -482, 162, scale).value();
    const auto poster = CareerEventMap(4, 1, 197, 171, scale).value();
    const float zoom = scale == 1 ? 1.f : 1.2f;
    CHECK(grid.scale == Catch::Approx(zoom));
    CHECK(poster.scale == 1);
    const float spread = fm4_static_recomp::CalendarColumnSpread(scale);
    const auto divider = CareerEventMap(5, 2, 121.5f, 51, scale).value();
    CHECK(divider(151) == Catch::Approx(151 + extra));
    if (scale > 1) {
      CHECK(poster(362) == Catch::Approx((divider(151) + 640 + extra) / 2));
      CHECK(grid(-512) - (-525 - extra) == Catch::Approx(divider(151) - grid(132 + spread)));
    }
    CHECK(CareerEventMap(5, 5, -135, 186, scale)->operator()(-512) == Catch::Approx(grid(-512)));
    CHECK(CareerEventMap(4, 1, -371, -286, scale)->offset == poster.offset);
    const auto credit = CareerEventMap(5, 2, 88, -19.5f, scale).value();
    CHECK(credit(151) == Catch::Approx(divider(151)));
    CHECK(credit(737) == Catch::Approx(737 + extra));
    const auto header = CareerEventMap(5, 2, 28.5f, 250, scale).value();
    CHECK(header(-525) == Catch::Approx(-525 - extra));
    CHECK(header(640) == Catch::Approx(640 + extra));
    CHECK_FALSE(CareerEventMap(3, 1, -482, 162, scale));
  }
}

TEST_CASE("Track layout description stays in its right column independently of the header", "[ultrawide]") {
  using fm4_static_recomp::IsTrackLayoutDescriptionAnchor;
  CHECK(IsTrackLayoutDescriptionAnchor(false, 370, 171));
  CHECK(IsTrackLayoutDescriptionAnchor(false, 369, 139));
  CHECK(IsTrackLayoutDescriptionAnchor(true, 355.5f, 119));
  CHECK(IsTrackLayoutDescriptionAnchor(true, 506, 171));
  CHECK(IsTrackLayoutDescriptionAnchor(true, 505, 150.5f));
  CHECK_FALSE(IsTrackLayoutDescriptionAnchor(true, 370, 171));
  CHECK_FALSE(IsTrackLayoutDescriptionAnchor(false, 15, -138));
  CHECK_FALSE(IsTrackLayoutDescriptionAnchor(true, 151, -138));
}

TEST_CASE("The taller track panel connects the header to the carousel without stretching its text", "[ultrawide]") {
  using namespace fm4_static_recomp;
  const auto divider = TrackPanelDividerMapY(0.9f);
  CHECK(divider(360) == Catch::Approx(400));
  CHECK(divider(-122) == Catch::Approx(-162));
  CHECK(IsTrackHeaderPlate(-582.5f, -0.5f));
  CHECK(IsTrackHeaderPlate(-582.5f, -59));
  CHECK(IsTrackHeaderPlate(-582.5f, -117.5f));
  CHECK_FALSE(IsTrackHeaderPlate(355.5f, 119));
}

TEST_CASE("Only the extra full-height picker title fade is suppressed", "[ultrawide]") {
  using namespace fm4_static_recomp;
  const UiBox fade{{-504, -486}, {-360, 362}};
  CHECK(IsPickerTitleFade(FreePlayPicker::kManufacturer, fade, -517, 1));
  CHECK(IsPickerTitleFade(FreePlayPicker::kTrack, fade, -517, 1));
  CHECK_FALSE(IsPickerTitleFade(FreePlayPicker::kCar, fade, -517, 1));
  CHECK_FALSE(IsPickerTitleFade(FreePlayPicker::kNone, fade, -517, 1));
  CHECK_FALSE(IsPickerTitleFade(FreePlayPicker::kTrack, {{-554, -536}, {-361, 361}}, 95, -360));
  CHECK_FALSE(IsPickerTitleFade(FreePlayPicker::kTrack, {{-103, -85}, {-250, -126}}, -119, 1));
}

TEST_CASE("Track divider overlay retains its native origin under the list", "[ultrawide]") {
  using fm4_static_recomp::IsTrackDividerOverlay;
  CHECK(IsTrackDividerOverlay(0, 0, 10, 25, -189));
  CHECK_FALSE(IsTrackDividerOverlay(0, 0, 0, 25, -189));
  CHECK_FALSE(IsTrackDividerOverlay(0, 0, 10, 0, 0));
  CHECK_FALSE(IsTrackDividerOverlay(220, 0, 10, 25, -189));
}

TEST_CASE("Only initialized Free Play pickers adapt with their own layouts", "[ultrawide]") {
  using fm4_static_recomp::FreePlayPicker;
  using fm4_static_recomp::RacePickerForScene;
  CHECK(RacePickerForScene(5, 101, 101, 102, 104, 105, true) == FreePlayPicker::kCar);
  CHECK(RacePickerForScene(5, 102, 101, 102, 104, 105, true) == FreePlayPicker::kManufacturer);
  CHECK(RacePickerForScene(5, 101, 101, 102, 104, 105, false) == FreePlayPicker::kNone);
  CHECK(RacePickerForScene(5, 102, 101, 102, 104, 105, false) == FreePlayPicker::kNone);
  CHECK(RacePickerForScene(5, 105, 101, 102, 104, 105, true) == FreePlayPicker::kTrack);
  CHECK(RacePickerForScene(5, 105, 101, 102, 104, 105, false) == FreePlayPicker::kNone);
  CHECK(RacePickerForScene(11, 105, 101, 102, 104, 105, true) == FreePlayPicker::kNone);
  CHECK(RacePickerForScene(5, 103, 101, 102, 104, 105, true) == FreePlayPicker::kNone);
  CHECK(RacePickerForScene(5, 104, 101, 102, 104, 105, true) == FreePlayPicker::kTrack);
  CHECK(RacePickerForScene(5, 104, 101, 102, 104, 105, false) == FreePlayPicker::kNone);
  CHECK(RacePickerForScene(11, 104, 101, 102, 104, 105, true) == FreePlayPicker::kNone);
  CHECK(RacePickerForScene(11, 102, 101, 102, 104, 105, true) == FreePlayPicker::kNone);
}

TEST_CASE("Test Drive shares only the initialized environment and track layout pickers", "[ultrawide]") {
  using fm4_static_recomp::FreePlayPicker;
  using fm4_static_recomp::RacePickerForScene;
  CHECK(RacePickerForScene(22, 105, 101, 102, 104, 105, true) == FreePlayPicker::kTrack);
  CHECK(RacePickerForScene(22, 104, 101, 102, 104, 105, true) == FreePlayPicker::kTrack);
  CHECK(RacePickerForScene(22, 105, 101, 102, 104, 105, false) == FreePlayPicker::kNone);
  CHECK(RacePickerForScene(22, 101, 101, 102, 104, 105, true) == FreePlayPicker::kNone);
  CHECK(RacePickerForScene(22, 102, 101, 102, 104, 105, true) == FreePlayPicker::kNone);
  CHECK(RacePickerForScene(22, 103, 101, 102, 104, 105, true) == FreePlayPicker::kNone);
}

TEST_CASE("Career car pickers share the matching native carousel only", "[ultrawide]") {
  using fm4_static_recomp::CareerCarsPickerForScene;
  using fm4_static_recomp::FreePlayPicker;
  const auto picker = [](uint32_t flow, uint32_t scene, bool initialized = true) {
    return CareerCarsPickerForScene(flow, scene, 1, 2, 3, 4, initialized);
  };
  CHECK(picker(10, 1) == FreePlayPicker::kCar);
  CHECK(picker(10, 2) == FreePlayPicker::kTrack);
  CHECK(picker(11, 3) == FreePlayPicker::kManufacturer);
  CHECK(picker(11, 4) == FreePlayPicker::kCar);
  CHECK(picker(11, 2) == FreePlayPicker::kNone);
  CHECK(picker(10, 3) == FreePlayPicker::kNone);
  CHECK(picker(10, 1, false) == FreePlayPicker::kNone);
}

TEST_CASE("Event pickers use only their own flow's initialized carousel", "[ultrawide]") {
  using fm4_static_recomp::EventPickerForScene;
  using fm4_static_recomp::FreePlayPicker;
  CHECK(EventPickerForScene(16, 1, 1, 2, true) == FreePlayPicker::kTrack);
  CHECK(EventPickerForScene(17, 2, 1, 2, true) == FreePlayPicker::kCar);
  CHECK(EventPickerForScene(17, 1, 1, 2, true) == FreePlayPicker::kNone);
  CHECK(EventPickerForScene(16, 2, 1, 2, true) == FreePlayPicker::kNone);
  CHECK(EventPickerForScene(16, 1, 1, 2, false) == FreePlayPicker::kNone);
  CHECK(EventPickerForScene(17, 2, 1, 2, false) == FreePlayPicker::kNone);
}

TEST_CASE("The manufacturer spotlight extends to the moved rail and history edges", "[ultrawide]") {
  using fm4_static_recomp::PlacePickerBackdrop;
  constexpr XSpan source{-525.0f, 355.0f};
  for (const auto& [scale, left, right] : {std::array{1.3125f, -725.0f, 555.0f},
                                        std::array{2.0f, -1165.0f, 995.0f}}) {
    const auto geometry = PlacePickerBackdrop(source, scale).geometry;
    CHECK(geometry(source.lo) == Catch::Approx(left));
    CHECK(geometry(source.hi) == Catch::Approx(right));
  }
}

TEST_CASE("Picker warehouse fills the widened panel with one aspect-preserving crop", "[ultrawide]") {
  using fm4_static_recomp::PlacePickerBackdrop;
  constexpr XSpan source{-525.0f, 640.0f};
  const auto [uncropped, full_height] = PlacePickerBackdrop(source, 1.2f, 281.0f);
  CHECK(uncropped.scale == 1.0f);
  CHECK(uncropped(source.lo) == Catch::Approx(-653.0f));
  CHECK(full_height.identity());
  for (const auto& [scale, left, right] : {std::array{1.3125f, -725.0f, 559.0f},
                                           std::array{2.0f, -1165.0f, 999.0f}}) {
    const auto [geometry, texture] = PlacePickerBackdrop(source, scale, 281.0f);
    CHECK(geometry(source.lo) == Catch::Approx(left));
    CHECK(geometry(source.hi) == Catch::Approx(right));
    CHECK(texture(0.8f) == Catch::Approx(0.8f));
    CHECK(texture(0.0f) > 0.0f);
    CHECK(texture(1.0f) < 1.0f);
    CHECK(texture(1.0f) - texture(0.0f) == Catch::Approx((source.hi - source.lo) / (right - left)));
  }
  for (const float scale : {1.0f, 0.9f}) {
    const auto [geometry, texture] = PlacePickerBackdrop(source, scale);
    CHECK(geometry.identity());
    CHECK(texture.identity());
  }
}

TEST_CASE("The manufacturer history follows its panel without scaling its text", "[ultrawide]") {
  using fm4_static_recomp::ManufacturerHistoryMap;
  CHECK(ManufacturerHistoryMap(365.0f, 139.0f, 2.0f)(365.0f) == Catch::Approx(1005.0f));
  CHECK(ManufacturerHistoryMap(365.0f, 171.0f, 1.3125f)(365.0f) == Catch::Approx(565.0f));
  CHECK(ManufacturerHistoryMap(365.0f, 171.0f, 1.3125f).scale == 1.0f);
  CHECK(ManufacturerHistoryMap(365.0f, 171.0f, 0.9f).identity());
  CHECK(ManufacturerHistoryMap(364.0f, 65.0f, 2.0f).identity());
}

TEST_CASE("Only native picker rows can enter the newly visible margins", "[ultrawide]") {
  using fm4_static_recomp::OffUiCanvasSpan;
  const fm4_static_recomp::UiBox incoming{{795.0f, 1015.0f}, {-250.0f, -127.0f}};
  CHECK_FALSE(OffUiCanvasSpan(incoming, 2.0f, true));
  CHECK_FALSE(OffUiCanvasSpan(incoming, 1.3125f, true));
  CHECK(OffUiCanvasSpan(incoming, 2.0f, false));
  CHECK_FALSE(OffUiCanvasSpan({incoming.x, {-220.0f, -140.0f}}, 2.0f, true));
  CHECK_FALSE(OffUiCanvasSpan({{1250.0f, 1470.0f}, incoming.y}, 2.0f, true));
  CHECK(OffUiCanvasSpan({{1290.0f, 1510.0f}, incoming.y}, 2.0f, true));
}

TEST_CASE("Only a native carousel row cancels the changing parent anchor", "[ultrawide]") {
  using fm4_static_recomp::NativePickerRowPlacement;
  const std::array<uint32_t, 9> rows{0x100, 0x200};
  for (const XMap inherited : {XMap{1.0f, -640.0f}, XMap{1.0f, 640.0f}, XMap{1.5f, -200.0f}}) {
    const auto placement = NativePickerRowPlacement(rows, 0x200, inherited);
    REQUIRE(placement);
    CHECK((*placement)(inherited(-85.0f)) == Catch::Approx(-85.0f));
    CHECK((*placement)(inherited(135.0f)) == Catch::Approx(135.0f));
    CHECK_FALSE(NativePickerRowPlacement(rows, 0x300, inherited));
    CHECK_FALSE(NativePickerRowPlacement(rows, 0, inherited));
  }
}

TEST_CASE("Both expanded pickers publish their outer native rows", "[ultrawide]") {
  using namespace fm4_static_recomp;
  CHECK(PickerRowCount(FreePlayPicker::kManufacturer, 60) == 15);
  CHECK(PickerRowCount(FreePlayPicker::kManufacturer, 36) == 9);
  CHECK(PickerRowCount(FreePlayPicker::kCar, 60) == 15);
  CHECK(PickerRowCount(FreePlayPicker::kCar, 36) == 9);
  CHECK(PickerRowCount(FreePlayPicker::kManufacturer, 61) == 0);
  std::array<uint32_t, 15> packets{};
  packets.back() = 0x700;
  CHECK(NativePickerRowPlacement(packets, 0x700, XMap{}).has_value());
}

TEST_CASE("Both native pickers extend their clip only on a supporting wide runtime", "[ultrawide]") {
  using fm4_static_recomp::FreePlayPicker;
  using fm4_static_recomp::PickerCarouselWide;
  CHECK(PickerCarouselWide(FreePlayPicker::kCar, 2.0f, true));
  CHECK(PickerCarouselWide(FreePlayPicker::kManufacturer, 1.3125f, true));
  CHECK_FALSE(PickerCarouselWide(FreePlayPicker::kNone, 2.0f, true));
  CHECK_FALSE(PickerCarouselWide(FreePlayPicker::kCar, 0.9f, true));
  CHECK_FALSE(PickerCarouselWide(FreePlayPicker::kCar, 1.0f, true));
  CHECK_FALSE(PickerCarouselWide(FreePlayPicker::kCar, 2.0f, false));
}

TEST_CASE("The carousel shade follows the new edges but stops at the selected cell", "[ultrawide]") {
  using fm4_static_recomp::PickerCarouselMap;
  const XMap left = PickerCarouselMap({{-745.0f, -85.0f}, {-250.0f, -127.0f}}, 2.0f);
  CHECK(left(-745.0f) == Catch::Approx(-1385.0f));
  CHECK(left(-85.0f) == Catch::Approx(-85.0f));
  const XMap right = PickerCarouselMap({{135.0f, 795.0f}, {-250.0f, -127.0f}}, 1.3125f);
  CHECK(right(135.0f) == Catch::Approx(135.0f));
  CHECK(right(795.0f) == Catch::Approx(995.0f));
  CHECK(PickerCarouselMap({{-85.0f, 135.0f}, {-250.0f, -127.0f}}, 2.0f).identity());
}

TEST_CASE("Carousel separators cover a raster pixel without shifting their centers", "[ultrawide]") {
  for (float scale : {1.0f, 1.241f, 1.3125f, 2.0f}) {
    for (float left : {-526.0f, -306.0f, 355.0f, 575.0f}) {
      const auto map = fm4_static_recomp::PickerCarouselMap({{left, left + 1}, {-250, -127}}, scale);
      CHECK(map(left + 1) - map(left) == Catch::Approx(scale == 1.0f ? 1.0f : 2.0f * scale).margin(0.0002));
      CHECK(map(left + 0.5f) == Catch::Approx(left + 0.5f));
    }
  }
}

TEST_CASE("The carousel progress thumb stays proportional through the widened track", "[ultrawide]") {
  using fm4_static_recomp::PickerCarouselMap;
  const XMap track = PickerCarouselMap({{-525.0f, 575.0f}, {-257.0f, -250.0f}}, 1.3125f);
  CHECK(track(-525.0f) == Catch::Approx(-725.0f));
  CHECK(track(575.0f) == Catch::Approx(775.0f));
  const XMap thumb = PickerCarouselMap({{-525.0f, -465.0f}, {-256.0f, -251.0f}}, 1.3125f);
  CHECK(thumb(-525.0f) == Catch::Approx(-725.0f));
  CHECK(thumb.scale == 1.0f);
  const XMap last = PickerCarouselMap({{515.0f, 575.0f}, {-256.0f, -251.0f}}, 1.3125f);
  CHECK(last(575.0f) == Catch::Approx(775.0f));
}

TEST_CASE("The picker stretches inset panel plates to their matching rail edges", "[ultrawide]") {
  constexpr XSpan panel{-525.0f, 640.0f};
  const XMap picker = UiPlacementMap(UiPlacement::kStretch, panel, 2.0f, true);
  CHECK(picker(-525.0f) == Catch::Approx(-1165.0f));
  CHECK(picker(640.0f) == Catch::Approx(1280.0f));
  const XMap other = UiPlacementMap(UiPlacement::kStretch, panel, 2.0f);
  CHECK(other(-525.0f) == Catch::Approx(-525.0f));
}

TEST_CASE("The tall picker's header fills its extra height without moving the preview", "[ultrawide]") {
  using fm4_static_recomp::UiPlacementMapY;
  const auto title = UiPlacementMapY(UiPlacement::kRight, {191.0f, 308.0f}, 0.9f, true);
  CHECK(title(191.0f) == Catch::Approx(191.0f));
  CHECK(title(308.0f) == Catch::Approx(348.0f));
  CHECK(UiPlacementMapY(UiPlacement::kLeft, {-252.0f, -128.0f}, 0.9f, true)(-128.0f) == Catch::Approx(-168.0f));
  CHECK(UiPlacementMapY(UiPlacement::kLeft, {-325.0f, -301.0f}, 0.9f, true)(-325.0f) == Catch::Approx(-365.0f));
  CHECK(UiPlacementMapY(UiPlacement::kRight, {191.0f, 308.0f}, 0.9f)(191.0f) == Catch::Approx(231.0f));
}

TEST_CASE("The race view widens by the window's aspect over 16:9", "[ultrawide]") {
  CHECK(UltrawideScale(2560, 1080) == Catch::Approx(2560.0 / 1080.0 / (16.0 / 9.0)));
  CHECK(UltrawideScale(5120, 1440) == Catch::Approx(2.0));
  CHECK(UltrawideScale(1920, 1080) == 1.0f);
}

TEST_CASE("A window wider than 32:9 keeps the 32:9 view", "[ultrawide]") {
  CHECK(UltrawideScale(7680, 1440) == Catch::Approx(2.0));
}

TEST_CASE("A 16:9 or unsized window keeps the console's view", "[ultrawide]") {
  CHECK(UltrawideScale(1920, 1080) == 1.0f);
  CHECK(UltrawideScale(1280, 720) == 1.0f);
  CHECK(UltrawideScale(0, 0) == 1.0f);
  CHECK(UltrawideScale(0, 1080) == 1.0f);
  CHECK(UltrawideScale(2560, 0) == 1.0f);
}

TEST_CASE("A 16:10 window narrows the race view, a narrower one keeps 16:10", "[ultrawide]") {
  CHECK(UltrawideScale(1920, 1200) == Catch::Approx(0.9));
  CHECK(UltrawideScale(1900, 1200) == Catch::Approx(0.9));
  CHECK(UltrawideScale(1600, 1200) == Catch::Approx(0.9));
  CHECK(UltrawideScale(1280, 1024) == Catch::Approx(0.9));
  CHECK(UltrawideScale(5760, 1080) == Catch::Approx(2.0));
}

TEST_CASE("Vert+ widens the vertical field of view to keep the horizontal one", "[ultrawide]") {
  CHECK(VertPlusFov(1.0f, 1.0f) == 1.0f);
  CHECK(VertPlusFov(1.0f, 2.0f) == 1.0f);
  const float fov = VertPlusFov(1.0f, 0.9f);
  CHECK(fov > 1.0f);
  CHECK(1.0 / std::tan(fov / 2.0) == Catch::Approx(0.9 / std::tan(0.5)));
}

TEST_CASE("ultrawide squeezes one axis at a time", "[ultrawide]") {
  for (const float scale : {0.9f, 1.0f, 1.5f, 2.0f}) {
    const auto out = UltrawideOutputsFor(scale);
    CHECK_FALSE((out.squeeze_x > 1.0f && out.squeeze_y > 1.0f));
  }
  const auto narrow = UltrawideOutputsFor(0.9f);
  CHECK(narrow.squeeze_x == 1.0f);
  CHECK(narrow.squeeze_y == Catch::Approx(1.0 / 0.9));
  CHECK(narrow.source_aspect == Catch::Approx(1.6));
  const auto plain = UltrawideOutputsFor(1.0f);
  CHECK(plain.squeeze_x == 1.0f);
  CHECK(plain.squeeze_y == 1.0f);
  CHECK(plain.source_aspect == 0.0f);
  const auto wide = UltrawideOutputsFor(1.5f);
  CHECK(wide.squeeze_x == Catch::Approx(1.5));
  CHECK(wide.squeeze_y == 1.0f);
  CHECK(wide.source_aspect == Catch::Approx(16.0 / 9.0 * 1.5));
}

TEST_CASE("An older runtime keeps wide presentation without enabling a tall view", "[ultrawide]") {
  const auto wide = UltrawideOutputsFor(1.5f, false, false);
  CHECK(wide.scale == 1.5f);
  CHECK(wide.squeeze_x == 1.5f);
  CHECK(wide.legacy_stretch);
  const auto tall = UltrawideOutputsFor(0.9f, false, false);
  CHECK(tall.scale == 1.0f);
  CHECK(tall.squeeze_y == 1.0f);
  CHECK_FALSE(tall.legacy_stretch);
  CHECK(UltrawideOutputsFor(0.9f, false, true).scale == 1.0f);
  CHECK(UltrawideOutputsFor(0.9f, true, false).scale == 1.0f);
}

TEST_CASE("The race view goes wide on its first tick", "[ultrawide]") {
  WideViewSwitch view;
  CHECK_FALSE(view.Tick(false));
  CHECK_FALSE(view.wide());
  CHECK(view.Tick(true));
  CHECK(view.wide());
  CHECK_FALSE(view.Tick(true));
}

TEST_CASE("Frames go back to 16:9 only after 30 ticks without the race view", "[ultrawide]") {
  WideViewSwitch view;
  view.Tick(true);
  for (uint32_t tick = 0; tick < WideViewSwitch::kNarrowAfterTicks; ++tick) {
    CHECK_FALSE(view.Tick(false));
  }
  CHECK(view.wide());
  CHECK(view.Tick(false));
  CHECK_FALSE(view.wide());
}

TEST_CASE("A missed showroom update does not flicker but leaving the showroom resets aspect", "[ultrawide]") {
  WideViewSwitch view;
  CHECK_FALSE(view.Tick(false, true));
  CHECK(view.Tick(true, true));
  for (int tick = 0; tick < 12; ++tick) CHECK_FALSE(view.Tick(false, true));
  CHECK(view.wide());
  CHECK(view.Tick(true, false));
  CHECK_FALSE(view.wide());
  CHECK_FALSE(view.Tick(false, true));
}

TEST_CASE("A short gap in the race view does not count towards going back", "[ultrawide]") {
  WideViewSwitch view;
  view.Tick(true);
  for (uint32_t tick = 0; tick < 20; ++tick) view.Tick(false);
  view.Tick(true);
  for (uint32_t tick = 0; tick < 20; ++tick) view.Tick(false);
  CHECK(view.wide());
}

UiSibling Quad(float x0, float x1, float y0, float y1) {
  UiSibling sibling{{}, true};
  sibling.box.x.Add(x0, x1);
  sibling.box.y.Add(y0, y1);
  return sibling;
}

UiSibling Group(float x0, float x1, float y0, float y1) {
  UiSibling sibling = Quad(x0, x1, y0, y1);
  sibling.quad = false;
  return sibling;
}

XSpan Span(float lo, float hi) {
  XSpan span;
  span.Add(lo, hi);
  return span;
}

TEST_CASE("UI on one side of the canvas goes to that window edge", "[ultrawide]") {
  // Race HUD: place on the left, laps on the right.
  const auto placed = PlaceUiSiblings({Quad(-600, -480, 250, 330), Quad(500, 620, 280, 350)});
  CHECK(placed == std::vector{UiPlacement::kLeft, UiPlacement::kRight});
  // 21:9: the canvas edges (+-640) land on +-840 in the squeezed UI.
  CHECK(UiPlacementMap(UiPlacement::kLeft, Span(-600, -480), 1.3125f)(-640) == Catch::Approx(-840));
  CHECK(UiPlacementMap(UiPlacement::kRight, Span(500, 620), 1.3125f)(640) == Catch::Approx(840));
}

TEST_CASE("UI across the middle stays, with what overlaps it", "[ultrawide]") {
  // A table across the middle, a frame line touching it, a bar below on the right.
  const auto placed = PlaceUiSiblings(
      {Group(-271, 587, 100, 240), Quad(-275, -273, 90, 250), Group(365, 640, -300, -280)});
  CHECK(placed == std::vector{UiPlacement::kCentre, UiPlacement::kCentre, UiPlacement::kRight});
}

TEST_CASE("A panel's border goes with its panel, however close to the middle", "[ultrawide]") {
  // Pause: the left panel's parts reach x -290; a red rule at the right edge.
  const auto placed = PlaceUiSiblings({Quad(-645, -535, 300, 316), Quad(-290, -289, -361, 361),
                                       Quad(-323, -305, -361, 361), Quad(575, 685, -295, -291)});
  CHECK(placed == std::vector{UiPlacement::kLeft, UiPlacement::kLeft, UiPlacement::kLeft,
                              UiPlacement::kRight});
}

TEST_CASE("A bar from the middle to one edge reaches that window edge", "[ultrawide]") {
  // Pause: the button bar's rule starts under the table and ends at the right edge.
  const auto placed = PlaceUiSiblings({Quad(-280, 640, -292, -291), Group(-280, 640, -300, -280)});
  CHECK(placed == std::vector{UiPlacement::kStretch, UiPlacement::kContainer});
  const XMap map = UiPlacementMap(UiPlacement::kStretch, Span(-280, 640), 1.3125f);
  CHECK(map(-280) == Catch::Approx(-280));
  CHECK(map(640) == Catch::Approx(840));
}

TEST_CASE("A rule ending near an edge keeps its gap to that edge", "[ultrawide]") {
  // Pause: the rule ends at 569, its red tail at 601..640 moves with the right edge.
  const auto placed = PlaceUiSiblings({Quad(-280, 569, -293, -292), Quad(601, 640, -293, -292)});
  CHECK(placed == std::vector{UiPlacement::kStretch, UiPlacement::kRight});
  const XMap map = UiPlacementMap(UiPlacement::kStretch, Span(-280, 569), 1.3125f);
  CHECK(map(-280) == Catch::Approx(-280));
  CHECK(map(569) == Catch::Approx(769));
}

TEST_CASE("A table across the middle ending near an edge stays whole", "[ultrawide]") {
  CHECK(PlaceUiSiblings({Group(-271, 587, 100, 240)}) == std::vector{UiPlacement::kCentre});
}

TEST_CASE("UI a few pixels apart does not belong together", "[ultrawide]") {
  // Pause: the menu list ends 7 px left of a table that stays.
  const auto placed = PlaceUiSiblings({Group(-535, -287, -300, 195), Group(-280, 587, -300, 240)});
  CHECK(placed == std::vector{UiPlacement::kLeft, UiPlacement::kCentre});
}

TEST_CASE("A full-width quad stretches to both window edges", "[ultrawide]") {
  CHECK(PlaceUiSiblings({Quad(-640, 640, -360, 360)}) == std::vector{UiPlacement::kStretch});
  const XMap map = UiPlacementMap(UiPlacement::kStretch, Span(-640, 640), 1.3125f);
  CHECK(map(-640) == Catch::Approx(-840));
  CHECK(map(640) == Catch::Approx(840));
  CHECK(map(0) == Catch::Approx(0).margin(1e-4));
}

TEST_CASE("A wide quad from one edge stretches to that edge only", "[ultrawide]") {
  CHECK(PlaceUiSiblings({Quad(-525, 640, 192, 308)}) == std::vector{UiPlacement::kStretch});
  const XMap map = UiPlacementMap(UiPlacement::kStretch, Span(-525, 640), 1.3125f);
  CHECK(map(-525) == Catch::Approx(-525));
  CHECK(map(640) == Catch::Approx(840));
}

TEST_CASE("A group moves as one; a full-width one leaves it to its children", "[ultrawide]") {
  // The race HUD's left widgets in one layer, and a layer across the canvas.
  const auto placed = PlaceUiSiblings({Group(-600, -380, -330, 330), Group(-640, 640, -360, 360)});
  CHECK(placed == std::vector{UiPlacement::kLeft, UiPlacement::kContainer});
}

TEST_CASE("A layer reaching both safe edges leaves it to its children", "[ultrawide]") {
  // The race HUD with the digital speedometer ends at 571, short of the full width.
  CHECK(PlaceUiSiblings({Group(-574, 571, -324, 318)}) == std::vector{UiPlacement::kContainer});
}

TEST_CASE("UI near the middle stays there", "[ultrawide]") {
  // The countdown digit's text origin at x 5, beside the race HUD's widgets.
  const auto placed =
      PlaceUiSiblings({Group(5, 5, 21, 21), Group(-574, -380, -324, -138), Group(338, 579, -326, -138)});
  CHECK(placed == std::vector{UiPlacement::kCentre, UiPlacement::kLeft, UiPlacement::kRight});
}

TEST_CASE("Taller race UI anchors whole groups vertically", "[ultrawide]") {
  const auto placed = fm4_static_recomp::PlaceUiSiblingsY(
      {Group(-180, 180, -340, -290), Group(-80, 80, -30, 30), Quad(-30, 30, 30, 46),
       Group(-220, 240, 290, 340), Quad(-640, 640, -360, 360), Group(-640, 640, -350, 350)});
  REQUIRE(placed == std::vector{UiPlacement::kLeft, UiPlacement::kCentre, UiPlacement::kCentre,
                                UiPlacement::kRight, UiPlacement::kStretch, UiPlacement::kContainer});
  using fm4_static_recomp::UiPlacementMapY;
  const auto bottom = UiPlacementMapY(placed[0], Span(-340, -290), 0.9f);
  CHECK(bottom(-340.0f) == Catch::Approx(-380.0f));
  CHECK(bottom(-290.0f) == Catch::Approx(-330.0f));
  const auto top = UiPlacementMapY(placed[3], Span(290, 340), 0.9f);
  CHECK(top(290.0f) == Catch::Approx(330.0f));
  CHECK(top(340.0f) == Catch::Approx(380.0f));
  CHECK(UiPlacementMapY(placed[1], Span(-30, 30), 0.9f)(0.0f) == 0.0f);
  const auto full = UiPlacementMapY(placed[4], Span(-360, 360), 0.9f);
  CHECK(full(-360.0f) == Catch::Approx(-400.0f));
  CHECK(full(360.0f) == Catch::Approx(400.0f));
}

TEST_CASE("A HUD layer reaching from the countdown to an edge lets its children anchor", "[ultrawide]") {
  const auto placed = fm4_static_recomp::PlaceUiSiblingsY(
      {Group(-205, 205, 21, 318), Group(-205, 205, -318, -21), Group(-205, 205, 230, 318)});
  CHECK(placed == std::vector{UiPlacement::kContainer, UiPlacement::kContainer, UiPlacement::kRight});
}

TEST_CASE("A taller race footer keeps its edge when the steering telemetry overlaps it", "[ultrawide]") {
  using fm4_static_recomp::PlaceUiSiblingsY;
  using fm4_static_recomp::UiPlacementMapY;
  const auto footer = Group(-576.0f, 576.0f, -324.0f, -293.5f);
  for (const float panel_bottom : {-284.4f, -309.0f}) {
    const auto placed = PlaceUiSiblingsY({Group(-567.4f, -444.6f, panel_bottom, 230.0f), footer});
    CHECK(placed[0] == UiPlacement::kCentre);
    const auto map = UiPlacementMapY(placed[1], footer.box.y, 0.9f);
    CHECK(map(-294.0f) == Catch::Approx(-334.0f));
    CHECK(map(-314.0f) == Catch::Approx(-354.0f));
  }
}

TEST_CASE("A taller HUD control's viewport follows its anchor without changing height", "[ultrawide]") {
  using fm4_static_recomp::PlaceUiViewportY;
  CHECK(PlaceUiViewportY(50, 60, 0, 720, {1, 40}, 0.9f) == PixelSpan{42, 60});
  CHECK(PlaceUiViewportY(610, 60, 10, 720, {1, -40}, 0.9f) == PixelSpan{619, 60});
  CHECK(PlaceUiViewportY(790, 30, 100, 720, {1, -40}, 0.9f) == PixelSpan{790, 30});
}

TEST_CASE("A text spans its measured width by its alignment", "[ultrawide]") {
  const auto span = [](XSpan s) { return std::vector{s.lo, s.hi}; };
  CHECK(span(TextSpan(0, 120, 0, false)) == std::vector{0.0f, 120.0f});
  CHECK(span(TextSpan(1, 120, 7, false)) == std::vector{-60.0f, 60.0f});
  CHECK(span(TextSpan(2, 120, -120, false)) == std::vector{-120.0f, 0.0f});
  CHECK(span(TextSpan(0, 20, 0, true)) == std::vector{-20.0f, 0.0f});
  CHECK(TextSpan(1, 0, 0, false).empty());
  CHECK(TextSpan(3, 120, 0, false).empty());
}

TEST_CASE("UI centred on the middle stays there", "[ultrawide]") {
  // The rewind prompt, wider than the middle, beside the race HUD's widgets.
  const auto placed = PlaceUiSiblings({Group(-150, 140, -323, -291), Group(-574, -380, -324, -138)});
  CHECK(placed == std::vector{UiPlacement::kCentre, UiPlacement::kLeft});
}

TEST_CASE("UI reaching a little past the middle stays on its side", "[ultrawide]") {
  // Photo mode's button hints, with the effects' extra buttons; a table across the middle.
  const auto placed = PlaceUiSiblings({Group(-106, 451, -329, -297), Group(-271, 587, 100, 240)});
  CHECK(placed == std::vector{UiPlacement::kRight, UiPlacement::kCentre});
}

TEST_CASE("Nothing drawn yet decides nothing", "[ultrawide]") {
  CHECK(PlaceUiSiblings({UiSibling{}}) == std::vector{UiPlacement::kUnknown});
}

TEST_CASE("Off-canvas UI stays off the wide window", "[ultrawide]") {
  const auto placed = PlaceUiSiblings({Quad(-898, -642, -37, 27), Quad(642, 900, 0, 10)});
  REQUIRE(placed == std::vector{UiPlacement::kLeft, UiPlacement::kRight});
  CHECK(UiPlacementMap(UiPlacement::kLeft, Span(-898, -642), 1.3125f)(-642) < -840);
}

TEST_CASE("A placement undoes and composes", "[ultrawide]") {
  const XMap stretch{1.3125f, 0.0f}, shift{1.0f, -200.0f};
  CHECK(stretch.Inverse(stretch(300)) == Catch::Approx(300));
  CHECK(stretch.Then(shift)(100) == Catch::Approx(1.3125 * 100 - 200));
  const XMap both = stretch.Then(shift);
  CHECK(both.Then(both.Inverted())(123) == Catch::Approx(123));
  CHECK(both.Inverted()(both(-77)) == Catch::Approx(-77));
  CHECK(XMap{}.identity());
  CHECK_FALSE(shift.identity());
}

TEST_CASE("A UI control's viewport follows its element into the squeezed frame", "[ultrawide]") {
  // The race minimap at 21:9: 65..258 of 1280 in 16:9, its element moved to the left edge.
  const float scale = 1.3125f;
  const XMap left = UiPlacementMap(UiPlacement::kLeft, Span(-575, -382), scale);
  // The width stays; the centre goes where the squeeze about it leaves the map 65 window pixels
  // from the left edge after the stretch, as in 16:9.
  const PixelSpan placed = PlaceUiViewportX(65, 193, 0, 1280, left, scale);
  CHECK(placed == PixelSpan{27, 193});
  CHECK((placed.x + 96.5 - 96.5 / scale) * scale == Catch::Approx(65).margin(1));
  CHECK(PlaceUiViewportX(65, 193, 0, 1280, XMap{}, 1.0f) == PixelSpan{65, 193});
  // An unplaced control's centre is squeezed about the screen's centre like the HUD.
  CHECK(PlaceUiViewportX(740, 200, 0, 1280, XMap{}, 2.0f) == PixelSpan{640, 200});
  // At 32:9 the left-placed minimap's viewport would start at -16: it stays on the screen.
  CHECK(PlaceUiViewportX(65, 193, 0, 1280,
                         UiPlacementMap(UiPlacement::kLeft, Span(-575, -382), 2.0f),
                         2.0f) == PixelSpan{0, 193});
  CHECK(PlaceUiViewportX(1022, 193, 0, 1280,
                         UiPlacementMap(UiPlacement::kRight, Span(382, 575), 2.0f),
                         2.0f) == PixelSpan{1087, 193});
}
