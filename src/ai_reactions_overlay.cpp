// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// The AI reactions on screen: a few lines at the left, each a race position, an emoji
// (Twemoji, assets/twemoji, built in by CMakeLists.txt) and the driver's words, and the same
// emoji in a bubble over the car that said it.
#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <imgui.h>
#include <rex/logging.h>
#include <rex/ui/image_decode.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/immediate_drawer.h>

#include "ai_reactions.h"
#include "twemoji_images.h"

namespace fm4_static_recomp::aireactions {
namespace {

class ReactionsOverlay final : public rex::ui::ImGuiDialog {
 public:
  ReactionsOverlay(rex::ui::ImGuiDrawer* imgui_drawer, rex::ui::ImmediateDrawer* immediate_drawer)
      : ImGuiDialog(imgui_drawer) {
    if (!immediate_drawer) {
      return;
    }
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
    DrawFloating(io, font, draw);
    DrawFeed(io, font, draw);
  }

 private:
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
    const float text_size = 30.0f * scale;
    const float icon = 40.0f * scale;
    const float pad = 8.0f * scale;
    const float gap = 6.0f * scale;
    const float row = icon + 2.0f * pad;
    float y = io.DisplaySize.y * 0.30f;
    const float x = io.DisplaySize.x * 0.02f;
    for (const FeedLine& line : lines) {
      const auto alpha = [&](float a) { return int(255.0f * a * line.alpha); };
      const std::string label = DriverLabel(line.name, line.position);
      const ImVec2 label_size = font->CalcTextSizeA(text_size, 1e9f, 0.0f, label.c_str());
      const ImVec2 text_extent = font->CalcTextSizeA(text_size, 1e9f, 0.0f, line.text.c_str());
      const float label_width = std::max(label_size.x, text_size * 1.4f);
      const float width = pad + label_width + pad + icon + pad + text_extent.x + pad * 1.5f;
      draw->AddRectFilled({x, y}, {x + width, y + row}, IM_COL32(10, 12, 16, alpha(0.62f)),
                          6.0f * scale);
      // The driver's name (or race position), in the game's yellow.
      draw->AddRectFilled({x, y}, {x + pad + label_width + pad * 0.5f, y + row},
                          IM_COL32(250, 200, 30, alpha(0.9f)), 6.0f * scale,
                          ImDrawFlags_RoundCornersLeft);
      const float text_y = y + (row - label_size.y) * 0.5f;
      draw->AddText(font, text_size, {x + pad + (label_width - label_size.x) * 0.5f, text_y},
                    IM_COL32(10, 12, 16, alpha(1.0f)), label.c_str());
      float cursor = x + pad + label_width + pad;
      DrawImage(draw, line.emoji, {cursor, y + pad}, {cursor + icon, y + pad + icon},
                alpha(1.0f));
      cursor += icon + pad;
      draw->AddText(font, text_size, {cursor, text_y}, IM_COL32(245, 245, 245, alpha(1.0f)),
                    line.text.c_str());
      y += row + gap;
    }
  }

  std::array<std::unique_ptr<rex::ui::ImmediateTexture>, size_t(Emoji::kCount)> textures_;
};

}  // namespace

std::unique_ptr<rex::ui::ImGuiDialog> CreateOverlay(rex::ui::ImGuiDrawer* imgui_drawer,
                                                    rex::ui::ImmediateDrawer* immediate_drawer) {
  return std::make_unique<ReactionsOverlay>(imgui_drawer, immediate_drawer);
}

}  // namespace fm4_static_recomp::aireactions
