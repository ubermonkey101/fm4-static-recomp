// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// The AI reactions feed on screen: a few lines at the left, each a race position, an emoji
// (Twemoji, assets/twemoji, built in by CMakeLists.txt) and the driver's words.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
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

// Baked at this size and drawn smaller or larger with the screen.
constexpr float kFontPixels = 48.0f;
ImFont* g_font = nullptr;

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
    const std::vector<FeedLine> lines = VisibleLines();
    if (lines.empty() || io.DisplaySize.y <= 0.0f) {
      return;
    }
    ImFont* const font = g_font ? g_font : ImGui::GetFont();
    ImDrawList* const draw = ImGui::GetForegroundDrawList();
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
      const std::string label = "P" + std::to_string(line.position);
      const ImVec2 label_size = font->CalcTextSizeA(text_size, 1e9f, 0.0f, label.c_str());
      const ImVec2 text_extent = font->CalcTextSizeA(text_size, 1e9f, 0.0f, line.text.c_str());
      const float label_width = std::max(label_size.x, text_size * 1.4f);
      const float width = pad + label_width + pad + icon + pad + text_extent.x + pad * 1.5f;
      draw->AddRectFilled({x, y}, {x + width, y + row}, IM_COL32(10, 12, 16, alpha(0.62f)),
                          6.0f * scale);
      // The race position, in the game's yellow.
      draw->AddRectFilled({x, y}, {x + pad + label_width + pad * 0.5f, y + row},
                          IM_COL32(250, 200, 30, alpha(0.9f)), 6.0f * scale,
                          ImDrawFlags_RoundCornersLeft);
      const float text_y = y + (row - label_size.y) * 0.5f;
      draw->AddText(font, text_size, {x + pad + (label_width - label_size.x) * 0.5f, text_y},
                    IM_COL32(10, 12, 16, alpha(1.0f)), label.c_str());
      float cursor = x + pad + label_width + pad;
      if (const auto& texture = textures_[size_t(line.emoji)]) {
        const ImTextureID id = ImTextureID(reinterpret_cast<uintptr_t>(texture.get()));
        draw->AddImage(ImTextureRef(id), {cursor, y + pad}, {cursor + icon, y + pad + icon},
                       {0, 0}, {1, 1}, IM_COL32(255, 255, 255, alpha(1.0f)));
      }
      cursor += icon + pad;
      draw->AddText(font, text_size, {cursor, text_y}, IM_COL32(245, 245, 245, alpha(1.0f)),
                    line.text.c_str());
      y += row + gap;
    }
  }

 private:
  std::array<std::unique_ptr<rex::ui::ImmediateTexture>, size_t(Emoji::kCount)> textures_;
};

}  // namespace

void SetupOverlayFonts(ImGuiIO& io) {
  if (!Enabled() || g_font) {
    return;
  }
  std::vector<std::filesystem::path> candidates;
#ifdef _WIN32
  char* windows = nullptr;
  size_t length = 0;
  if (_dupenv_s(&windows, &length, "WINDIR") == 0 && windows) {
    candidates.push_back(std::filesystem::path(windows) / "Fonts" / "segoeuib.ttf");
  }
  std::free(windows);
#else
  candidates.push_back("/System/Library/Fonts/Supplemental/Arial Bold.ttf");
#endif
  for (const auto& path : candidates) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) {
      continue;
    }
    // ImGui's own font stays the default for every other window.
    if (io.Fonts->Fonts.empty()) {
      io.Fonts->AddFontDefault();
    }
    g_font = io.Fonts->AddFontFromFileTTF(path.string().c_str(), kFontPixels);
    REXLOG_INFO("AI reactions: feed font {}{}", path.string(), g_font ? "" : " failed to load");
    return;
  }
  REXLOG_INFO("AI reactions: no system font found, the feed uses ImGui's own");
}

std::unique_ptr<rex::ui::ImGuiDialog> CreateOverlay(rex::ui::ImGuiDrawer* imgui_drawer,
                                                    rex::ui::ImmediateDrawer* immediate_drawer) {
  return std::make_unique<ReactionsOverlay>(imgui_drawer, immediate_drawer);
}

}  // namespace fm4_static_recomp::aireactions
