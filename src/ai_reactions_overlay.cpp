// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// The AI reactions on screen: a few lines at the left, each a driver's name, an emoji
// (Twemoji, assets/twemoji, built in by CMakeLists.txt) and the driver's words, and the same
// emoji in a bubble over the car that said it.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <imgui.h>
#include <rex/logging.h>
#include <rex/ui/image_decode.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/immediate_drawer.h>

#include "ai_reactions.h"
#include "twemoji_images.h"
#include "ui/hostui/glyph_atlas.h"
#include "ui/hostui/ui_archive.h"
#include "ui/hostui/ui_fonts.h"
#include "ui/hostui/vector_font.h"

namespace fm4_static_recomp::aireactions {
namespace {

using hostui::GlyphAtlas;
using hostui::VectorFont;

// The game's fonts (Fonts.zip: A Swiss 721 Bold Condensed, B Swiss 721 Medium), read once:
// the overlay comes and goes with the feed. The UI thread's.
enum class Face { kCondensed, kMedium, kCount };

struct GameFonts {
  bool tried = false;
  std::optional<VectorFont> faces[size_t(Face::kCount)];
  bool loaded() const { return faces[0] && faces[1]; }
};

const GameFonts& LoadGameFonts(const std::filesystem::path& fonts_zip) {
  static GameFonts fonts;
  if (fonts.tried) {
    return fonts;
  }
  fonts.tried = true;
  const auto archive = hostui::UiArchive::Open(fonts_zip);
  if (!archive) {
    REXLOG_WARN("AI reactions: cannot open {}; the feed uses ImGui's font", fonts_zip.string());
    return fonts;
  }
  for (size_t face = 0; face < size_t(Face::kCount); ++face) {
    if (auto data = archive->Read(hostui::kUiFontMembers[face])) {
      fonts.faces[face] = VectorFont::Parse(*data);
    }
    if (!fonts.faces[face]) {
      REXLOG_WARN("AI reactions: cannot read the game font {}; the feed uses ImGui's font",
                  hostui::kUiFontMembers[face]);
      return fonts;
    }
  }
  REXLOG_INFO("AI reactions: the feed uses the game's fonts");
  return fonts;
}

class ReactionsOverlay final : public rex::ui::ImGuiDialog {
 public:
  ReactionsOverlay(rex::ui::ImGuiDrawer* imgui_drawer, rex::ui::ImmediateDrawer* immediate_drawer,
                   const std::filesystem::path& fonts_zip)
      : ImGuiDialog(imgui_drawer), drawer_(immediate_drawer) {
    if (!immediate_drawer) {
      return;
    }
    fonts_ = &LoadGameFonts(fonts_zip);
    size_t loaded = 0;
    for (size_t i = 0; i < size_t(Emoji::kCount); ++i) {
      const std::string_view code_point = EmojiCodePoint(Emoji(i));
      for (const twemoji::Image& image : twemoji::kImages) {
        if (image.code_point != code_point) {
          continue;
        }
        int width = 0, height = 0;
        const std::vector<uint8_t> pixels =
            rex::ui::DecodeImageRGBA(image.data, image.size, width, height);
        if (!pixels.empty()) {
          textures_[i] = immediate_drawer->CreateTexture(
              uint32_t(width), uint32_t(height), rex::ui::ImmediateTextureFilter::kLinear, false,
              pixels.data());
          loaded += textures_[i] ? 1 : 0;
        }
      }
    }
    REXLOG_INFO("AI reactions: overlay shown ({} of {} emoji images)", loaded,
                size_t(Emoji::kCount));
  }

  ~ReactionsOverlay() override { REXLOG_INFO("AI reactions: overlay hidden"); }

 protected:
  void OnDraw(ImGuiIO& io) override {
    if (io.DisplaySize.y <= 0.0f) {
      return;
    }
    // ImGui's own font: the app's ImGui drawer builds its font atlas itself, after any font
    // added from outside it.
    ImFont* const font = ImGui::GetFont();
    ImDrawList* const draw = ImGui::GetForegroundDrawList();
    // Textures replaced last frame are no longer drawn from.
    retired_.clear();
    DrawFloating(io, font, draw);
    DrawFeed(io, font, draw);
  }

 private:
  // One face at one pixel size, and its texture.
  struct Text {
    std::unique_ptr<GlyphAtlas> atlas;
    std::unique_ptr<rex::ui::ImmediateTexture> texture;
  };

  // Null without the game's fonts.
  Text* TextFor(Face face, float pixels) {
    if (!drawer_ || !fonts_ || !fonts_->loaded()) {
      return nullptr;
    }
    const std::pair<int, int> key(int(face), std::max(1, int(std::lround(pixels))));
    auto [it, added] = texts_.try_emplace(key);
    if (added) {
      it->second.atlas =
          std::make_unique<GlyphAtlas>(*fonts_->faces[size_t(face)], float(key.second));
    }
    return &it->second;
  }

  // Adds the glyphs of `string` before anything is drawn from the texture this frame.
  void Prepare(Text& text, std::string_view string) {
    if (text.atlas->Prepare(hostui::DecodeUtf8(string)) || !text.texture) {
      if (text.texture) {
        retired_.push_back(std::move(text.texture));
      }
      text.texture = drawer_->CreateTexture(text.atlas->width(), text.atlas->height(),
                                            rex::ui::ImmediateTextureFilter::kLinear, false,
                                            text.atlas->rgba().data());
    }
  }

  // Draws `string` with its baseline at `baseline`; returns its width.
  float DrawGameText(ImDrawList* draw, const Text& text, std::string_view string, float x,
                     float baseline, ImU32 color) {
    const GlyphAtlas& atlas = *text.atlas;
    if (!text.texture) {
      return 0.0f;
    }
    const ImTextureID id = ImTextureID(reinterpret_cast<uintptr_t>(text.texture.get()));
    const float inverse_width = 1.0f / float(atlas.width());
    const float inverse_height = 1.0f / float(atlas.height());
    const std::u32string decoded = hostui::DecodeUtf8(string);
    float pen = std::round(x);
    const float pen_y = std::round(baseline);
    for (const char32_t code_point : decoded) {
      const GlyphAtlas::Entry* entry = atlas.Find(code_point);
      if (!entry) {
        continue;
      }
      if (entry->width && entry->height) {
        const float x0 = std::round(pen) + float(entry->left);
        const float y0 = pen_y + float(entry->top);
        draw->AddImage(ImTextureRef(id), {x0, y0},
                       {x0 + float(entry->width), y0 + float(entry->height)},
                       {float(entry->x) * inverse_width, float(entry->y) * inverse_height},
                       {float(entry->x + entry->width) * inverse_width,
                        float(entry->y + entry->height) * inverse_height},
                       color);
      }
      pen += entry->advance;
    }
    return atlas.Measure(decoded);
  }

  rex::ui::ImmediateDrawer* drawer_ = nullptr;
  const GameFonts* fonts_ = nullptr;
  std::map<std::pair<int, int>, Text> texts_;
  std::vector<std::unique_ptr<rex::ui::ImmediateTexture>> retired_;

  void DrawImage(ImDrawList* draw, Emoji emoji, ImVec2 min, ImVec2 max, int alpha) {
    if (const auto& texture = textures_[size_t(emoji)]) {
      const ImTextureID id = ImTextureID(reinterpret_cast<uintptr_t>(texture.get()));
      draw->AddImage(ImTextureRef(id), min, max, {0, 0}, {1, 1}, IM_COL32(255, 255, 255, alpha));
    }
  }

  // Each emote in a round bubble over its car, its tail pointing down at the car.
  void DrawFloating(ImGuiIO& io, ImFont* font, ImDrawList* draw) {
    const float width = io.DisplaySize.x, height = io.DisplaySize.y;
    for (const FloatingEmote& emote : FloatingEmotes()) {
      const float x = emote.placement.x * width;
      const float y = emote.placement.y * height;
      const float size = emote.placement.size * height * emote.scale;
      const auto alpha = [&](float a) { return int(255.0f * a * emote.alpha); };
      if (emote.marker) {
        const std::string label = "P" + std::to_string(emote.position);
        const float text_size = std::max(16.0f, size * 0.45f);
        const ImVec2 extent = font->CalcTextSizeA(text_size, 1e9f, 0.0f, label.c_str());
        const float pad = text_size * 0.25f;
        draw->AddRectFilled({x - extent.x * 0.5f - pad, y - extent.y * 0.5f - pad},
                            {x + extent.x * 0.5f + pad, y + extent.y * 0.5f + pad},
                            IM_COL32(250, 200, 30, 220), pad);
        draw->AddText(font, text_size, {x - extent.x * 0.5f, y - extent.y * 0.5f},
                      IM_COL32(10, 12, 16, 255), label.c_str());
        continue;
      }
      const float radius = size * 0.5f;
      // The tail: a triangle under the bubble.
      draw->AddTriangleFilled({x - radius * 0.35f, y + radius * 0.75f},
                              {x + radius * 0.35f, y + radius * 0.75f}, {x, y + radius * 1.35f},
                              IM_COL32(255, 255, 255, alpha(0.88f)));
      draw->AddCircleFilled({x, y}, radius, IM_COL32(255, 255, 255, alpha(0.88f)), 40);
      const float icon = radius * 0.78f;
      DrawImage(draw, emote.emoji, {x - icon, y - icon}, {x + icon, y + icon}, alpha(1.0f));
    }
  }

  void DrawFeed(ImGuiIO& io, ImFont* font, ImDrawList* draw) {
    const std::vector<FeedLine> lines = VisibleLines();
    if (lines.empty()) {
      return;
    }
    const float scale = io.DisplaySize.y / 1080.0f;
    const float icon = 40.0f * scale;
    const float pad = 8.0f * scale;
    const float gap = 6.0f * scale;
    const float row = icon + 2.0f * pad;
    // The game's fonts: the name in its bold condensed face, the words in its medium one.
    Text* const label_font = TextFor(Face::kCondensed, 34.0f * scale);
    Text* const words_font = TextFor(Face::kMedium, 28.0f * scale);
    const bool game_fonts = label_font && words_font;
    std::vector<std::string> labels;
    for (const FeedLine& line : lines) {
      labels.push_back(DriverLabel(line.name, line.position));
      if (game_fonts) {
        Prepare(*label_font, labels.back());
        Prepare(*words_font, line.text);
      }
    }
    const float text_size = 30.0f * scale;  // ImGui's font
    const auto measure = [&](Text* text, const std::string& string) {
      return text ? text->atlas->Measure(hostui::DecodeUtf8(string))
                  : font->CalcTextSizeA(text_size, 1e9f, 0.0f, string.c_str()).x;
    };
    // Where the baseline goes to centre a face's capitals in the row.
    const auto baseline = [&](Text* text, float top) {
      if (text) {
        return top + (row + text->atlas->ascent() * 0.72f) * 0.5f;
      }
      return top + (row - font->CalcTextSizeA(text_size, 1e9f, 0.0f, "P").y) * 0.5f;
    };
    float y = io.DisplaySize.y * 0.30f;
    const float x = io.DisplaySize.x * 0.02f;
    for (size_t i = 0; i < lines.size(); ++i) {
      const FeedLine& line = lines[i];
      const std::string& label = labels[i];
      const auto alpha = [&](float a) { return int(255.0f * a * line.alpha); };
      Text* const label_text = game_fonts ? label_font : nullptr;
      Text* const words_text = game_fonts ? words_font : nullptr;
      const float label_width = std::max(measure(label_text, label), text_size * 1.4f);
      const float words_width = measure(words_text, line.text);
      const float width = pad + label_width + pad + icon + pad + words_width + pad * 1.5f;
      draw->AddRectFilled({x, y}, {x + width, y + row}, IM_COL32(10, 12, 16, alpha(0.62f)),
                          6.0f * scale);
      // The driver's name (or race position), in the game's yellow.
      draw->AddRectFilled({x, y}, {x + pad + label_width + pad * 0.5f, y + row},
                          IM_COL32(250, 200, 30, alpha(0.9f)), 6.0f * scale,
                          ImDrawFlags_RoundCornersLeft);
      const float label_x = x + pad + (label_width - measure(label_text, label)) * 0.5f;
      if (label_text) {
        DrawGameText(draw, *label_text, label, label_x, baseline(label_text, y),
                     IM_COL32(10, 12, 16, alpha(1.0f)));
      } else {
        draw->AddText(font, text_size, {label_x, baseline(nullptr, y)},
                      IM_COL32(10, 12, 16, alpha(1.0f)), label.c_str());
      }
      float cursor = x + pad + label_width + pad;
      DrawImage(draw, line.emoji, {cursor, y + pad}, {cursor + icon, y + pad + icon},
                alpha(1.0f));
      cursor += icon + pad;
      if (words_text) {
        DrawGameText(draw, *words_text, line.text, cursor, baseline(words_text, y),
                     IM_COL32(245, 245, 245, alpha(1.0f)));
      } else {
        draw->AddText(font, text_size, {cursor, baseline(nullptr, y)},
                      IM_COL32(245, 245, 245, alpha(1.0f)), line.text.c_str());
      }
      y += row + gap;
    }
  }

  std::array<std::unique_ptr<rex::ui::ImmediateTexture>, size_t(Emoji::kCount)> textures_;
};

}  // namespace

std::unique_ptr<rex::ui::ImGuiDialog> CreateOverlay(rex::ui::ImGuiDrawer* imgui_drawer,
                                                    rex::ui::ImmediateDrawer* immediate_drawer,
                                                    const std::filesystem::path& fonts_zip) {
  return std::make_unique<ReactionsOverlay>(imgui_drawer, immediate_drawer, fonts_zip);
}

}  // namespace fm4_static_recomp::aireactions
