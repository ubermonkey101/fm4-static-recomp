// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// The AI reactions on screen: a few lines at the left, each a driver's name, an emoji
// (Twemoji, assets/twemoji, built in by CMakeLists.txt) and the driver's words, and the same
// emoji in a bubble over the car that said it.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <thread>
#include <imgui.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ui/image_decode.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/immediate_drawer.h>

#include "ai_career.h"
#include "ai_career_spike.h"
#include "ai_paddock.h"
#include "ai_reactions.h"
#include "twemoji_images.h"
#include "ui/hostui/glyph_atlas.h"
#include "ui/hostui/ui_archive.h"
#include "ui/hostui/ui_fonts.h"
#include "ui/hostui/vector_font.h"
#include "ui/overlay_pacing.h"

REXCVAR_DEFINE_BOOL(fm4_ai_overlay_pacing, true, "Forza Motorsport 4",
                    "AI reactions: while the reactions or the debug view are on screen, present "
                    "each game frame once (no extra paints at the display's rate)");

REXCVAR_DECLARE(bool, fm4_ai_band_slow_field);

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

// While any dialog is up, the presenter paints on the UI thread at the display's rate on top of
// the game's frames: more presents than game frames, unevenly spaced (a frame counter reads high,
// the picture stutters). While the overlay is up, the game's own "present each frame once" mode
// is on, and each paint waits for a new game frame.
constexpr const char* kSourcePresentation = "pinyon_shift_fh1_source_presentation";

class ReactionsOverlay final : public rex::ui::ImGuiDialog {
 public:
  ReactionsOverlay(rex::ui::ImGuiDrawer* imgui_drawer, rex::ui::ImmediateDrawer* immediate_drawer,
                   const std::filesystem::path& fonts_zip)
      : ImGuiDialog(imgui_drawer), drawer_(immediate_drawer) {
    pacing_ = REXCVAR_GET(fm4_ai_overlay_pacing);
    if (pacing_) {
      saved_presentation_ = overlaypacing::Hold("AI reactions");
    }
    last_frames_ = GuestFrames();
    window_start_ = std::chrono::steady_clock::now();
    window_frames_ = last_frames_;
    if (!immediate_drawer) {
      return;
    }
    fonts_ = &LoadGameFonts(fonts_zip);
    REXLOG_INFO("AI reactions: overlay shown ({} emoji images built in); paints {}",
                std::size(twemoji::kImages),
                pacing_ ? std::format("paced to game frames ({} was {})", kSourcePresentation,
                                      saved_presentation_)
                        : "not paced (fm4_ai_overlay_pacing=false)");
  }

  ~ReactionsOverlay() override {
    LogPaints(true);
    if (pacing_) {
      overlaypacing::Release();
    }
    REXLOG_INFO("AI reactions: overlay hidden");
  }

 protected:
  // Waits (at most 40 ms: pauses and loading still repaint) until a game frame has been
  // presented since the last paint, so each paint shows a new frame.
  void Pace() {
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    uint64_t frames = GuestFrames();
    if (pacing_ && frames == last_frames_) {
      const auto deadline = start + std::chrono::milliseconds(40);
      while (frames == last_frames_ && Clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        frames = GuestFrames();
      }
      ++waits_;
      if (frames == last_frames_) {
        ++timeouts_;
      }
      wait_ms_ += std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    }
    last_frames_ = frames;
    ++paints_;
    LogPaints(false);
  }

  // Every 5 s, and when hidden: paints against game frames.
  void LogPaints(bool hiding) {
    const auto now = std::chrono::steady_clock::now();
    const uint64_t frames = GuestFrames();
    const double seconds = std::chrono::duration<double>(now - window_start_).count();
    if (seconds >= 5.0 || (hiding && seconds >= 0.5)) {
      REXLOG_INFO("AI overlay: {:.1f} paints/s for {:.1f} game frames/s over {:.1f} s ({}; "
                  "{} waited {:.1f} ms mean, {} with no new frame; {}={})",
                  paints_ / seconds, double(frames - window_frames_) / seconds, seconds,
                  pacing_ ? "paced" : "not paced", waits_, waits_ ? wait_ms_ / waits_ : 0.0,
                  timeouts_, kSourcePresentation, rex::cvar::GetFlagByName(kSourcePresentation));
      window_start_ = now;
      window_frames_ = frames;
      paints_ = waits_ = timeouts_ = 0;
      wait_ms_ = 0;
    }
  }

  void OnDraw(ImGuiIO& io) override {
    Pace();
    if (io.DisplaySize.y <= 0.0f) {
      return;
    }
    const auto started = std::chrono::steady_clock::now();
    struct Timed {
      std::chrono::steady_clock::time_point started;
      ~Timed() {
        NoteOverlayDraw(std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - started)
                            .count());
      }
    } timed{started};
    // ImGui's own font: the app's ImGui drawer builds its font atlas itself, after any font
    // added from outside it.
    ImFont* const font = ImGui::GetFont();
    ImDrawList* const draw = ImGui::GetForegroundDrawList();
    // Textures replaced last frame are no longer drawn from.
    retired_.clear();
    DrawFloating(io, font, draw);
    DrawFeed(io, font, draw);
    DrawReputation(io, font, draw);
    DrawDebug(io, font, draw);
    DrawCards(io, font, draw);
    DrawSpikePanel(io, font, draw);
  }

  // Career spike S5 (ai_career_spike.h): a test panel the D-pad moves while the game ignores it.
  void DrawSpikePanel(ImGuiIO& io, ImFont* font, ImDrawList* draw) {
    const std::string panel = aicareerspike::Panel();
    if (panel.empty()) {
      return;
    }
    const float size = 26.0f * io.DisplaySize.y / 1080.0f;
    const ImVec2 extent = font->CalcTextSizeA(size, 1e9f, 0.0f, panel.c_str());
    const float x = (io.DisplaySize.x - extent.x) * 0.5f;
    const float y = io.DisplaySize.y * 0.06f;
    draw->AddRectFilled({x - 12, y - 8}, {x + extent.x + 12, y + extent.y + 8},
                        IM_COL32(120, 20, 20, 220), 6.0f);
    draw->AddText(font, size, {x, y}, IM_COL32(255, 255, 255, 255), panel.c_str());
  }

 private:
  // One face at one pixel size, and its texture.
  bool pacing_ = false;
  std::string saved_presentation_;
  uint64_t last_frames_ = 0, window_frames_ = 0;
  std::chrono::steady_clock::time_point window_start_;
  uint64_t paints_ = 0, waits_ = 0, timeouts_ = 0;
  double wait_ms_ = 0;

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

  // An emoji's texture, made the first time it is drawn; `grey`: desaturated and a little dim.
  rex::ui::ImmediateTexture* TextureFor(std::string_view code_point, bool grey) {
    const std::pair<std::string, bool> key(std::string(code_point), grey);
    if (const auto found = textures_.find(key); found != textures_.end()) {
      return found->second.get();
    }
    std::unique_ptr<rex::ui::ImmediateTexture>& texture = textures_[key];
    for (const twemoji::Image& image : twemoji::kImages) {
      if (image.code_point != code_point) {
        continue;
      }
      int width = 0, height = 0;
      std::vector<uint8_t> pixels = rex::ui::DecodeImageRGBA(image.data, image.size, width, height);
      if (pixels.empty()) {
        break;
      }
      if (grey) {
        for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
          const float luma = 0.299f * pixels[i] + 0.587f * pixels[i + 1] + 0.114f * pixels[i + 2];
          const uint8_t value = uint8_t(std::clamp(luma * 0.9f + 12.0f, 0.0f, 255.0f));
          pixels[i] = pixels[i + 1] = pixels[i + 2] = value;
        }
      }
      texture = drawer_->CreateTexture(uint32_t(width), uint32_t(height),
                                       rex::ui::ImmediateTextureFilter::kLinear, false,
                                       pixels.data());
      break;
    }
    if (!texture) {
      REXLOG_WARN("AI reactions: no emoji image for {}", code_point);
    }
    return texture.get();
  }

  void DrawImage(ImDrawList* draw, std::string_view code_point, bool grey, ImVec2 min, ImVec2 max,
                 int alpha) {
    if (!drawer_ || code_point.empty()) {
      return;
    }
    if (rex::ui::ImmediateTexture* const texture = TextureFor(code_point, grey)) {
      const ImTextureID id = ImTextureID(reinterpret_cast<uintptr_t>(texture));
      draw->AddImage(ImTextureRef(id), min, max, {0, 0}, {1, 1}, IM_COL32(255, 255, 255, alpha));
    }
  }

  static std::string_view CodeOf(const std::string& code, Emoji emoji) {
    return code.empty() ? EmojiCodePoint(emoji) : std::string_view(code);
  }

  // A small name tag centred under (x, top).
  void DrawNameTag(ImDrawList* draw, ImFont* font, const std::string& name, float x, float top,
                   float size, int alpha, bool grey) {
    if (name.empty()) {
      return;
    }
    const ImVec2 extent = font->CalcTextSizeA(size, 1e9f, 0.0f, name.c_str());
    const float pad = size * 0.25f;
    draw->AddRectFilled({x - extent.x * 0.5f - pad, top},
                        {x + extent.x * 0.5f + pad, top + extent.y + pad * 0.5f},
                        grey ? IM_COL32(40, 42, 46, alpha * 3 / 4) : IM_COL32(10, 12, 16, alpha * 3 / 4),
                        pad);
    draw->AddText(font, size, {x - extent.x * 0.5f, top + pad * 0.25f},
                  grey ? IM_COL32(200, 200, 200, alpha) : IM_COL32(250, 200, 30, alpha),
                  name.c_str());
  }

  // Each emote in a round bubble over its car, its tail pointing down at the car.
  void DrawFloating(ImGuiIO& io, ImFont* font, ImDrawList* draw) {
    const float width = io.DisplaySize.x, height = io.DisplaySize.y;
    const std::vector<FloatingEmote> emotes = FloatingEmotes();
    for (const FloatingEmote& emote : emotes) {
      const float x = emote.placement.x * width;
      const float y = emote.placement.y * height;
      const float size = emote.placement.size * height * emote.scale;
      const auto alpha = [&](float a) { return int(255.0f * a * emote.alpha); };
      if (emote.name_label) {
        continue;  // DrawMarkNames
      }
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
      if (emote.friend_marker || emote.rival_marker || emote.target_marker) {
        DrawCareerIcons(draw, emote, x, y - size * 0.95f, std::max(9.0f, size * 0.22f),
                        alpha(1.0f));
      }
      if (emote.target_marker) {
        continue;
      }
      if (emote.friend_marker) {
        // A friend of the player's: a light badge with a handshake, ringed in green, high over
        // the car.
        const float r = std::max(9.0f, size * 0.22f);
        const float cy = std::max(y - size * 0.95f, r + 4.0f);
        draw->AddCircleFilled({x, cy}, r, IM_COL32(235, 250, 238, alpha(0.85f)), 24);
        draw->AddCircle({x, cy}, r, IM_COL32(60, 190, 90, alpha(1.0f)), 24, 3.0f);
        const float icon = r * 0.72f;
        DrawImage(draw, emote.emoji_code, false, {x - icon, cy - icon}, {x + icon, cy + icon},
                  alpha(1.0f));
        continue;
      }
      if (emote.rival_marker) {
        // A rival of the player's: a dark badge with a dagger, ringed in red and white, high over
        // the car.
        const float r = std::max(9.0f, size * 0.22f);
        const float cy = std::max(y - size * 0.95f, r + 4.0f);
        draw->AddCircleFilled({x, cy}, r, IM_COL32(15, 15, 18, alpha(0.85f)), 24);
        draw->AddCircle({x, cy}, r, IM_COL32(255, 70, 50, alpha(1.0f)), 24, 3.0f);
        draw->AddCircle({x, cy}, r + 2.0f, IM_COL32(255, 255, 255, alpha(0.9f)), 24, 1.5f);
        const float icon = r * 0.72f;
        DrawImage(draw, emote.emoji_code, false, {x - icon, cy - icon}, {x + icon, cy + icon},
                  alpha(1.0f));
        continue;
      }
      DrawSpeech(io, font, draw, emote, x, y, size);
    }
    DrawMarkNames(io, font, draw, emotes);
  }

  // Every mark's driver's name beside it, over everything else; nearest first, each where it
  // covers no other mark or name.
  void DrawMarkNames(ImGuiIO& io, ImFont* font, ImDrawList* draw,
                     const std::vector<FloatingEmote>& emotes) {
    const float width = io.DisplaySize.x, height = io.DisplaySize.y;
    struct Mark {
      const FloatingEmote* emote;
      ImVec2 at;
      float reach;  // to its edge
    };
    std::vector<Mark> marks;
    std::vector<ImVec4> taken;
    for (const FloatingEmote& emote : emotes) {
      if (!emote.friend_marker && !emote.rival_marker && !emote.target_marker && !emote.name_label) {
        continue;
      }
      const float size = emote.placement.size * height * emote.scale;
      const float reach = emote.name_label
                              ? 0.0f
                              : std::max(9.0f, size * 0.22f) * (emote.target ? 1.95f : 1.2f);
      const ImVec2 at{emote.placement.x * width, emote.placement.y * height - size * 0.95f};
      marks.push_back({&emote, at, reach});
      taken.push_back({at.x - reach * 0.7f, at.y - reach * 0.7f, at.x + reach * 0.7f, at.y + reach * 0.7f});
    }
    for (auto mark = marks.rbegin(); mark != marks.rend(); ++mark) {
      const FloatingEmote& emote = *mark->emote;
      if (emote.name.empty()) {
        continue;
      }
      const float size = emote.placement.size * height * emote.scale;
      const float px = std::clamp(std::round(size * 0.3f), std::round(height * 0.02f),
                                  std::round(height * 0.028f));
      Text* const text = TextFor(Face::kCondensed, px);
      if (text) {
        Prepare(*text, emote.name);
      }
      const float pad = px * 0.3f, h = px * 1.24f;
      const float w = (text ? text->atlas->Measure(hostui::DecodeUtf8(emote.name))
                            : font->CalcTextSizeA(px, 1e9f, 0.0f, emote.name.c_str()).x) + pad * 2;
      const float gap = px * 0.2f;
      // Right, left, above, below; then beside it, further and further up.
      const float right = mark->at.x + mark->reach + gap, left = mark->at.x - mark->reach - gap - w;
      const float middle = mark->at.y - h * 0.5f, centre = mark->at.x - w * 0.5f;
      std::vector<ImVec2> places{{right, middle}, {left, middle},
                                 {centre, mark->at.y - mark->reach - gap - h},
                                 {centre, mark->at.y + mark->reach + gap}};
      for (int step = 1; step <= 4; ++step) {
        places.push_back({right, middle - float(step) * h * 1.05f});
        places.push_back({left, middle - float(step) * h * 1.05f});
      }
      if (emote.name_label) {
        places.insert(places.begin(), {centre, middle});  // over the car itself
      }
      ImVec2 spot = places.front();
      for (const ImVec2& place : places) {
        if (place.x >= 0 && place.x + w <= width &&
            std::ranges::none_of(taken, [&](const ImVec4& box) {
              return place.x < box.z && place.x + w > box.x && place.y < box.w && place.y + h > box.y;
            })) {
          spot = place;
          break;
        }
      }
      taken.push_back({spot.x, spot.y, spot.x + w, spot.y + h});
      const int alpha = int(255.0f * emote.alpha);
      const ImU32 color = emote.friend_marker  ? IM_COL32(150, 240, 170, alpha)
                          : emote.rival_marker ? IM_COL32(255, 140, 120, alpha)
                                               : IM_COL32(255, 255, 255, alpha);
      draw->AddRectFilled(spot, {spot.x + w, spot.y + h}, IM_COL32(10, 12, 16, alpha * 3 / 4), pad);
      if (text) {
        DrawGameText(draw, *text, emote.name, spot.x + pad,
                     spot.y + (h + text->atlas->ascent() * 0.72f) * 0.5f, color);
      } else {
        draw->AddText(font, px, {spot.x + pad, spot.y + (h - px) * 0.5f}, color, emote.name.c_str());
      }
    }
  }

  // The target's reticle: a ring with four ticks, and a dot in the middle when `dot`. It reaches
  // about 2 r from (x, y).
  static void DrawReticle(ImDrawList* draw, float x, float y, float r, int alpha, bool dot) {
    const ImU32 color = IM_COL32(255, 255, 255, alpha);
    const float ring = r * 1.45f;
    draw->AddCircle({x, y}, ring, IM_COL32(0, 0, 0, alpha / 2), 28, r * 0.42f);
    draw->AddCircle({x, y}, ring, color, 28, r * 0.22f);
    for (const auto& [dx, dy] : {std::pair{1.0f, 0.0f}, {-1.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, -1.0f}}) {
      draw->AddLine({x + dx * ring * 0.75f, y + dy * ring * 0.75f},
                    {x + dx * ring * 1.35f, y + dy * ring * 1.35f}, color, r * 0.22f);
    }
    if (dot) {
      draw->AddCircleFilled({x, y}, r * 0.28f, color, 12);
    }
  }

  // The season's icons over a car: the reticle round the mark, flames and a wrench beside it.
  void DrawCareerIcons(ImDrawList* draw, const FloatingEmote& emote, float x, float y, float r,
                       int alpha) {
    if (emote.target) {
      DrawReticle(draw, x, y, r, alpha, emote.target_marker);
    }
    const int icons = emote.heat + (emote.upgraded ? 1 : 0);
    const float icon = r * 1.1f;
    float left = x - icon * float(icons) * 0.5f;
    const float top = y - r * (emote.target ? 2.1f : 1.3f) - icon;
    for (int i = 0; i < icons; ++i) {
      DrawImage(draw, i < emote.heat ? "1f525" : "1f527", false, {left, top},
                {left + icon, top + icon}, alpha);
      left += icon;
    }
  }

  // The career season's cards (ai_career.h): the briefing, the result, the start banner and the
  // purse. Built by the season; only laid out here.
  void DrawCards(ImGuiIO& io, ImFont* font, ImDrawList* draw) {
    using aicareer::CardCell;
    using Kind = aicareer::CardRow::Kind;
    const double now =
        std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    for (const aicareer::Card& card : aicareer::VisibleCards(now)) {
      if (card.plain) {
        DrawPlain(io, font, draw, card);
        continue;
      }
      const float width = card.w * io.DisplaySize.x;
      const float most = card.h * io.DisplaySize.y;
      struct Style {
        Face face;
        float size, lead;
      };
      const auto style = [](Kind kind) -> Style {
        switch (kind) {
          case Kind::kTitle: return {Face::kCondensed, 40, 56};
          case Kind::kFlavor: return {Face::kMedium, 25, 36};
          case Kind::kHeader: return {Face::kCondensed, 20, 36};
          case Kind::kTable: return {Face::kCondensed, 25, 34};
          case Kind::kStats: return {Face::kCondensed, 36, 72};
          case Kind::kGap: return {Face::kMedium, 10, 14};
          case Kind::kPrompts: return {Face::kMedium, 19, 46};
          default: return {Face::kMedium, 21, 29};
        }
      };
      struct Line {
        const aicareer::CardRow* row;
        std::string words;  // of a wrapped row
        bool first = true;
      };
      float scale = io.DisplaySize.y / 1080.0f;
      std::vector<Line> lines;
      float height = 0, pad = 0;
      const auto measure = [&](Text* text, float px, std::string_view string) {
        return text ? text->atlas->Measure(hostui::DecodeUtf8(string))
                    : font->CalcTextSizeA(px, 1e9f, 0.0f, string.data(),
                                          string.data() + string.size()).x;
      };
      // Twice: smaller when it would not fit.
      for (int pass = 0; pass < 2; ++pass) {
        lines.clear();
        pad = 16.0f * scale;
        height = 2 * pad;
        for (const aicareer::CardRow& row : card.rows) {
          const Style s = style(row.kind);
          const float px = std::round(s.size * scale);
          Text* const text = TextFor(s.face, px);
          const bool wraps = row.cells.size() == 1 && row.kind != Kind::kTable &&
                             row.kind != Kind::kHeader && row.kind != Kind::kTitle &&
                             row.kind != Kind::kStats && row.kind != Kind::kPrompts;
          if (!wraps) {
            for (const CardCell& cell : row.cells) {
              if (text) {
                Prepare(*text, cell.text);
              }
              if (Text* const label = cell.label.empty() ? nullptr : LabelText(scale)) {
                Prepare(*label, cell.label);
              }
            }
            lines.push_back({&row, {}, true});
            height += s.lead * scale;
            continue;
          }
          const CardCell& cell = row.cells.front();
          if (text) {
            Prepare(*text, cell.text);
          }
          const float room = width - 2 * pad - float(cell.icons.size()) * px * 1.35f;
          std::string line;
          bool first = true;
          size_t at = 0;
          while (at < cell.text.size()) {
            size_t end = cell.text.find(' ', at);
            end = end == std::string::npos ? cell.text.size() : end + 1;
            const std::string word = cell.text.substr(at, end - at);
            if (!line.empty() && measure(text, px, line + word) > room) {
              lines.push_back({&row, std::exchange(line, {}), std::exchange(first, false)});
              height += s.lead * scale * 0.92f;
            }
            line += word;
            at = end;
          }
          lines.push_back({&row, line, first});
          height += s.lead * scale;
        }
        if (height <= most || pass == 1) {
          break;
        }
        scale *= std::max(0.6f, most / height) * 0.99f;
      }
      const auto alpha = [&](float a) { return int(255.0f * a * card.alpha); };
      const float x = card.x * io.DisplaySize.x;
      float y = card.y * io.DisplaySize.y;
      // The game's menu panels: square, near black, a red line along the top.
      const ImU32 red = IM_COL32(214, 48, 24, alpha(1.0f)), rule = IM_COL32(120, 120, 120, alpha(0.55f));
      const float hair = std::max(1.0f, std::round(1.5f * scale));
      draw->AddRectFilled({x, y}, {x + width, y + height}, IM_COL32(9, 9, 10, alpha(0.9f)));
      draw->AddRectFilled({x, y}, {x + width, y + hair * 1.5f}, red);
      std::vector<float> columns;  // of the table's header, marked down its rows
      const float left = x + pad, inner = width - 2 * pad;
      y += pad;
      for (size_t i = 0; i < lines.size(); ++i) {
        const Line& line = lines[i];
        const Style s = style(line.row->kind);
        const float px = std::round(s.size * scale);
        const bool more = i + 1 < lines.size() && lines[i + 1].row == line.row;
        const float lead = s.lead * scale * (more ? 0.92f : 1.0f);
        Text* const text = TextFor(s.face, px);
        const float row_left = left - pad * 0.5f, row_right = left + inner + pad * 0.5f;
        if (line.row->tint) {
          draw->AddRectFilled({row_left, y}, {row_right, y + lead}, Rgb(line.row->tint, alpha(0.16f)));
        }
        if (line.row->selected) {
          // As the game's menus mark an entry: black between two red lines.
          draw->AddRectFilled({row_left, y}, {row_right, y + lead}, IM_COL32(0, 0, 0, alpha(1.0f)));
          draw->AddRectFilled({row_left, y}, {row_right, y + hair}, red);
          draw->AddRectFilled({row_left, y + lead - hair}, {row_right, y + lead}, red);
        }
        if (line.row->kind == Kind::kHeader) {
          columns.clear();
          for (const CardCell& cell : line.row->cells) {
            if (cell.x > 0 && !cell.right) {
              columns.push_back(left + cell.x * inner - 12.0f * scale);
              draw->AddRectFilled({columns.back(), y + lead * 0.1f}, {columns.back() + hair, y + lead}, rule);
            }
          }
          draw->AddRectFilled({row_left, y + lead - hair}, {row_right, y + lead}, rule);
        } else if (line.row->kind == Kind::kTable) {
          for (const float column : columns) {
            for (float dot = y; dot < y + lead; dot += 5.0f * scale) {
              draw->AddRectFilled({column, dot}, {column + hair, dot + 2.0f * scale}, rule);
            }
          }
          if (line.row->tint && !columns.empty()) {
            // Where the game's grid has the car's colour.
            draw->AddRectFilled({columns.front(), y + hair}, {columns.front() + 6.0f * scale, y + lead - hair},
                                Rgb(line.row->tint, alpha(1.0f)));
          }
        } else if (line.row->kind != Kind::kGap) {
          columns.clear();
        }
        if (line.row->kind == Kind::kPrompts) {
          // The bar of buttons under the game's screens, from the right.
          if (card.rows.size() > 1) {
            draw->AddRectFilled({row_left, y + lead * 0.16f}, {row_right, y + lead * 0.16f + hair}, rule);
            draw->AddRectFilled({row_right - 60.0f * scale, y + lead * 0.16f},
                                {row_right, y + lead * 0.16f + hair * 1.5f}, red);
          }
          float bx = left + inner;
          const float middle = y + lead * 0.62f, radius = px * 0.62f;
          for (auto cell = line.row->cells.rbegin(); cell != line.row->cells.rend(); ++cell) {
            bx -= measure(text, px, cell->text);
            const ImU32 gray = Rgb(cell->color, alpha(1.0f));
            if (text) {
              DrawGameText(draw, *text, cell->text, bx, middle + text->atlas->ascent() * 0.36f, gray);
            } else {
              draw->AddText(font, px, {bx, middle - px * 0.5f}, gray, cell->text.c_str());
            }
            bx -= radius * 1.6f;
            DrawButton(draw, cell->button, {bx, middle}, radius, scale, alpha(1.0f));
            bx -= radius + 26.0f * scale;
          }
          y += lead;
          continue;
        }
        const bool wrapped = !line.words.empty();
        for (const CardCell& cell : line.row->cells) {
          const std::string& words = wrapped ? line.words : cell.text;
          float cx = left + cell.x * inner;
          if (!cell.label.empty()) {
            // A small label over its value, as on the game's track and event panels.
            Text* const label = LabelText(scale);
            const ImU32 khaki = IM_COL32(158, 146, 108, alpha(1.0f));
            if (label) {
              DrawGameText(draw, *label, cell.label, cx, y + lead * 0.28f, khaki);
            } else {
              draw->AddText(font, 18.0f * scale, {cx, y}, khaki, cell.label.c_str());
            }
          }
          const float text_y = cell.label.empty() ? y : y + lead * 0.16f;
          const float icon = px * 1.1f;
          const float icons = float(cell.icons.size()) * px * 1.35f;
          if (cell.right) {
            cx -= measure(text, px, words) + icons;
          }
          if (cell.pill) {
            const float edge = px * 0.3f;
            draw->AddRectFilled({cx, y + lead * 0.08f},
                                {cx + icons + measure(text, px, words) + 2 * edge, y + lead * 0.92f},
                                Rgb(cell.color, alpha(1.0f)));
            cx += edge;
          }
          if (line.first) {
            float ix = cx;
            for (const std::string& code : cell.icons) {
              const float iy = text_y + (lead - icon) * 0.5f;
              DrawImage(draw, code, false, {ix, iy}, {ix + icon, iy + icon}, alpha(1.0f));
              ix += px * 1.35f;
            }
          }
          cx += icons;
          const ImU32 color = Rgb(cell.pill ? 0x0A0C10 : cell.color, alpha(1.0f));
          if (text) {
            DrawGameText(draw, *text, words, cx,
                         text_y + (lead + text->atlas->ascent() * 0.72f) * 0.5f, color);
          } else {
            draw->AddText(font, px, {cx, text_y + (lead - px) * 0.5f}, color, words.c_str());
          }
        }
        y += lead;
      }
    }
  }

  // Words over the race with nothing behind them, centred, the icon after them.
  void DrawPlain(ImGuiIO& io, ImFont* font, ImDrawList* draw, const aicareer::Card& card) {
    const float scale = io.DisplaySize.y / 1080.0f;
    const float px = std::round(96.0f * scale);
    Text* const text = TextFor(Face::kCondensed, px);
    float y = card.y * io.DisplaySize.y;
    const int alpha = int(255.0f * card.alpha);
    for (const aicareer::CardRow& row : card.rows) {
      for (const aicareer::CardCell& cell : row.cells) {
        if (text) {
          Prepare(*text, cell.text);
        }
        const float wide = text ? text->atlas->Measure(hostui::DecodeUtf8(cell.text))
                                : font->CalcTextSizeA(px, 1e9f, 0.0f, cell.text.c_str()).x;
        const float icon = px * 1.05f;
        const float icons = float(cell.icons.size()) * icon * 1.25f;
        float x = card.x * io.DisplaySize.x + (card.w * io.DisplaySize.x - wide - icons) * 0.5f;
        const float baseline = y + (text ? text->atlas->ascent() : px);
        const float shadow = std::max(1.0f, 2.0f * scale);
        if (text) {
          DrawGameText(draw, *text, cell.text, x + shadow, baseline + shadow,
                       IM_COL32(0, 0, 0, alpha * 3 / 4));
          DrawGameText(draw, *text, cell.text, x, baseline, IM_COL32(255, 255, 255, alpha));
        } else {
          draw->AddText(font, px, {x, y}, IM_COL32(255, 255, 255, alpha), cell.text.c_str());
        }
        x += wide + icon * 0.35f;
        for (const std::string& code : cell.icons) {
          if (code == "reticle") {
            // The mark the target has over its car, as big as the words.
            const float r = icon * 0.25f;
            DrawReticle(draw, x + icon * 0.5f, y + px * 0.5f, r, alpha, true);
          } else {
            DrawImage(draw, code, false, {x, y + (px - icon) * 0.5f},
                      {x + icon, y + (px + icon) * 0.5f}, alpha);
          }
          x += icon * 1.25f;
        }
      }
      y += px * 1.3f;
    }
  }

  Text* LabelText(float scale) { return TextFor(Face::kMedium, std::round(18.0f * scale)); }

  // The game's button prompts: a face button's letter on its colour, or a D-pad direction.
  void DrawButton(ImDrawList* draw, const std::string& button, ImVec2 at, float radius, float scale,
                  int alpha) {
    const char which = button.empty() ? ' ' : button[0];
    const ImU32 fill = which == 'A'   ? IM_COL32(112, 124, 40, alpha)
                       : which == 'B' ? IM_COL32(150, 42, 38, alpha)
                                      : IM_COL32(105, 105, 105, alpha);
    draw->AddCircleFilled(at, radius, fill, 24);
    draw->AddCircle(at, radius, IM_COL32(0, 0, 0, alpha / 2), 24, 1.5f * scale);
    const ImU32 white = IM_COL32(240, 240, 240, alpha);
    const auto arrow = [&](float dx, float dy, float shift) {
      const float s = radius * 0.42f;
      const ImVec2 c{at.x + dx * shift, at.y + dy * shift};
      draw->AddTriangleFilled({c.x + dx * s, c.y + dy * s}, {c.x - dx * s * 0.6f - dy * s, c.y - dy * s * 0.6f + dx * s},
                              {c.x - dx * s * 0.6f + dy * s, c.y - dy * s * 0.6f - dx * s}, white);
    };
    if (which == 'A' || which == 'B') {
      const float px = std::round(radius * 1.35f);
      Text* const text = TextFor(Face::kCondensed, px);
      const std::string letter(1, which);
      if (text) {
        Prepare(*text, letter);
        DrawGameText(draw, *text, letter, at.x - text->atlas->Measure(hostui::DecodeUtf8(letter)) * 0.5f,
                     at.y + text->atlas->ascent() * 0.36f, white);
      }
    } else if (which == 'U') {
      arrow(0, -1, radius * 0.42f);
      arrow(0, 1, radius * 0.42f);
    } else if (which == 'L') {
      arrow(-1, 0, 0);
    } else if (which == 'R') {
      arrow(1, 0, 0);
    }
  }

  static ImU32 Rgb(uint32_t color, int alpha) {
    return IM_COL32((color >> 16) & 0xFF, (color >> 8) & 0xFF, color & 0xFF, alpha);
  }

  // A speech box over the car: the driver's name in their car's colour, the emoji and the
  // words, a tail down at the car. A rival's has a double frame and a RIVAL tab.
  void DrawSpeech(ImGuiIO& io, ImFont* font, ImDrawList* draw, const FloatingEmote& emote,
                  float x, float y, float size) {
    const bool grey = emote.grey;
    const float scale = io.DisplaySize.y / 1080.0f * (grey ? 0.75f : 1.0f);
    const auto alpha = [&](float a) { return int(255.0f * a * emote.alpha * (grey ? 0.85f : 1.0f)); };
    const uint32_t color = grey ? 0xB4B4B4u : (emote.color ? emote.color : 0xFAC81Eu);
    // Sizes in whole steps, so few glyph atlases are made.
    const float name_px = std::round(26.0f * scale);
    const float words_px = std::round(24.0f * scale);
    Text* name_text = TextFor(Face::kCondensed, name_px);
    Text* words_text = TextFor(Face::kMedium, words_px);
    if (!name_text || !words_text) {
      name_text = words_text = nullptr;
    }
    const std::string& name = emote.name;
    std::string words = emote.text.empty() ? std::string("...") : emote.text;
    if (words.size() > 64) {
      words = words.substr(0, 61) + "...";
    }
    if (name_text) {
      Prepare(*name_text, name);
      Prepare(*words_text, words);
    }
    const auto measure = [&](Text* text, float px, const std::string& string) {
      return text ? text->atlas->Measure(hostui::DecodeUtf8(string))
                  : font->CalcTextSizeA(px, 1e9f, 0.0f, string.c_str()).x;
    };
    const float pad = 7.0f * scale;
    const float icon = std::round(44.0f * scale * (0.85f + 0.15f * emote.scale));
    const float name_h = name_px * 1.05f;
    const float words_h = words_px * 1.1f;
    const float text_w = std::max(measure(name_text, name_px, name), measure(words_text, words_px, words));
    const float box_w = pad + icon + pad + text_w + pad * 1.6f;
    const float box_h = std::max(icon, name_h + words_h) + pad * 2.0f;
    // The box's bottom sits a little over the car; it pops up as it appears.
    const float lift = (1.0f - std::min(1.0f, emote.scale)) * 10.0f * scale;
    // Held on screen: a car close by has the point over it near the top (room for a rival's
    // teeth and RIVAL tab over the box).
    const float bottom = std::max(y - size * 0.15f + lift, box_h + 34.0f * scale);
    const float left = std::clamp(x - box_w * 0.5f, 4.0f, io.DisplaySize.x - box_w - 4.0f);
    const float top = bottom - box_h;
    const float rounding = 8.0f * scale;
    const ImU32 fill = grey ? IM_COL32(30, 32, 36, alpha(0.72f)) : IM_COL32(12, 14, 18, alpha(0.82f));
    const ImU32 trim = Rgb(color, alpha(1.0f));
    // The tail.
    const float tail_x = std::clamp(x, left + rounding * 2, left + box_w - rounding * 2);
    draw->AddTriangleFilled({tail_x - 9.0f * scale, bottom - 1.0f}, {tail_x + 9.0f * scale, bottom - 1.0f},
                            {tail_x, bottom + 14.0f * scale}, trim);
    draw->AddRectFilled({left, top}, {left + box_w, bottom}, fill, rounding);
    if (emote.friendly && !emote.rival && !grey) {
      // A friend's: a soft green double frame and a handshake on the box's left corner.
      draw->AddRect({left - 2.0f * scale, top - 2.0f * scale},
                    {left + box_w + 2.0f * scale, bottom + 2.0f * scale},
                    IM_COL32(60, 190, 90, alpha(0.95f)), rounding, 0, 2.5f * scale);
      draw->AddRect({left + 2.0f * scale, top + 2.0f * scale},
                    {left + box_w - 2.0f * scale, bottom - 2.0f * scale},
                    IM_COL32(200, 245, 210, alpha(0.7f)), rounding * 0.8f, 0, 1.5f * scale);
      const float badge = 22.0f * scale;
      DrawImage(draw, "1f91d", false, {left - badge * 0.4f, top - badge * 0.6f},
                {left + badge * 0.6f, top + badge * 0.4f}, alpha(1.0f));
    }
    if (emote.rival && !grey) {
      // A double frame: a rival's, whatever the colours.
      draw->AddRect({left, top}, {left + box_w, bottom}, IM_COL32(255, 255, 255, alpha(0.95f)), rounding, 0, 2.0f * scale);
      draw->AddRect({left + 3.0f * scale, top + 3.0f * scale}, {left + box_w - 3.0f * scale, bottom - 3.0f * scale},
                    trim, rounding * 0.7f, 0, 2.5f * scale);
      // The RIVAL tab with its dagger, over the box's left corner.
      const char* label = "RIVAL";
      const float tab_px = std::round(18.0f * scale);
      Text* tab_text = TextFor(Face::kCondensed, tab_px);
      if (tab_text) {
        Prepare(*tab_text, label);
      }
      const float tab_w = measure(tab_text, tab_px, label) + tab_px * 1.6f + pad;
      const float tab_h = tab_px * 1.3f;
      const ImVec2 t0{left + rounding, top - tab_h};
      draw->AddRectFilled(t0, {t0.x + tab_w, t0.y + tab_h}, IM_COL32(0, 0, 0, alpha(0.9f)), 4.0f * scale);
      draw->AddRect(t0, {t0.x + tab_w, t0.y + tab_h}, IM_COL32(255, 255, 255, alpha(0.95f)), 4.0f * scale, 0, 1.5f * scale);
      DrawImage(draw, "1f5e1", false, {t0.x + 3.0f * scale, t0.y + 2.0f * scale},
                {t0.x + 3.0f * scale + tab_h - 4.0f * scale, t0.y + tab_h - 2.0f * scale}, alpha(1.0f));
      const float lx = t0.x + tab_h + 2.0f * scale;
      if (tab_text) {
        DrawGameText(draw, *tab_text, label, lx, t0.y + (tab_h + tab_text->atlas->ascent() * 0.72f) * 0.5f,
                     IM_COL32(255, 255, 255, alpha(1.0f)));
      } else {
        draw->AddText(font, tab_px, {lx, t0.y}, IM_COL32(255, 255, 255, alpha(1.0f)), label);
      }
    } else {
      draw->AddRect({left, top}, {left + box_w, bottom}, trim, rounding, 0, (grey ? 2.0f : 3.0f) * scale);
    }
    // The season's icons on the box's top right corner: target, flames, wrench.
    if (!grey) {
      const float badge = 24.0f * scale;
      float bx = left + box_w - badge * 0.8f;
      const auto add = [&](const char* code) {
        DrawImage(draw, code, false, {bx, top - badge * 0.7f}, {bx + badge, top + badge * 0.3f},
                  alpha(1.0f));
        bx -= badge * 0.95f;
      };
      if (emote.upgraded) {
        add("1f527");
      }
      for (int i = 0; i < emote.heat; ++i) {
        add("1f525");
      }
      if (emote.target) {
        add("1f3af");
      }
    }
    DrawImage(draw, CodeOf(emote.emoji_code, emote.emoji), grey, {left + pad, top + (box_h - icon) * 0.5f},
              {left + pad + icon, top + (box_h - icon) * 0.5f + icon}, alpha(1.0f));
    const float tx = left + pad + icon + pad;
    const float block_top = top + (box_h - name_h - words_h) * 0.5f;
    if (name_text) {
      DrawGameText(draw, *name_text, name, tx, block_top + name_text->atlas->ascent(), trim);
      DrawGameText(draw, *words_text, words, tx, block_top + name_h + words_text->atlas->ascent(),
                   grey ? IM_COL32(200, 200, 200, alpha(1.0f)) : IM_COL32(245, 245, 245, alpha(1.0f)));
    } else {
      draw->AddText(font, name_px, {tx, block_top}, trim, name.c_str());
      draw->AddText(font, words_px, {tx, block_top + name_h},
                    grey ? IM_COL32(200, 200, 200, alpha(1.0f)) : IM_COL32(245, 245, 245, alpha(1.0f)),
                    words.c_str());
    }
  }

  // The debug view: a table of every AI driver at the top left, a tag under each car's bubble.
  void DrawDebug(ImGuiIO& io, ImFont* font, ImDrawList* draw) {
    const std::optional<DebugShown> view = VisibleDebug();
    if (!view) {
      return;
    }
    const float height = io.DisplaySize.y, width = io.DisplaySize.x;
    const float text = std::clamp(height * 0.016f, 11.0f, 20.0f);
    const float line = text * 1.2f;
    std::vector<std::string> rows{view->header};
    for (const DebugCar& car : view->cars) {
      rows.push_back(DebugRow(car));
    }
    float widest = 0;
    for (const std::string& row : rows) {
      widest = std::max(widest, font->CalcTextSizeA(text, 1e9f, 0.0f, row.c_str()).x);
    }
    const float pad = text * 0.4f;
    // At the bottom left, clear of the feed, the place counter and the speedometer.
    const float left = width * 0.012f;
    const float top = height * 0.985f - line * float(rows.size()) - pad;
    draw->AddRectFilled({left - pad, top - pad},
                        {left + widest + pad, top + line * float(rows.size()) + pad},
                        IM_COL32(8, 10, 14, 200), pad);
    for (size_t i = 0; i < rows.size(); ++i) {
      ImU32 color = IM_COL32(225, 228, 235, 255);
      if (i == 0) {
        color = IM_COL32(250, 200, 30, 255);
      } else {
        const DebugCar& car = view->cars[i - 1];
        if (car.sloppy || car.nerve == "rattled") {
          color = IM_COL32(240, 120, 90, 255);
        } else if (car.nerve == "locked in" || car.nerve == "focused" || car.torque > 1.0f) {
          color = IM_COL32(120, 220, 140, 255);
        } else if (car.craft != "racing" || car.mood != "normal") {
          color = IM_COL32(130, 190, 250, 255);
        }
      }
      draw->AddText(font, text, {left, top + line * float(i)}, color, rows[i].c_str());
    }
    // Tags over the cars, the nearest first; one that would cover another is left out.
    const float tag_text = text * 0.9f;
    std::vector<size_t> order;
    for (size_t i = 0; i < view->cars.size() && i < view->places.size(); ++i) {
      if (view->places[i]) {
        order.push_back(i);
      }
    }
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
      return view->places[a]->depth < view->places[b]->depth;
    });
    std::vector<ImVec4> taken;
    for (const size_t i : order) {
      const auto& at = view->places[i];
      const std::string tag = DebugTag(view->cars[i]);
      const ImVec2 extent = font->CalcTextSizeA(tag_text, 1e9f, 0.0f, tag.c_str());
      const float x = at->x * width - extent.x * 0.5f;
      const float y = at->y * height + at->size * height * 0.8f;
      const ImVec4 box{x - 3, y - 2, x + extent.x + 3, y + extent.y + 2};
      if (std::any_of(taken.begin(), taken.end(), [&](const ImVec4& other) {
            return box.x < other.z && other.x < box.z && box.y < other.w && other.y < box.w;
          })) {
        continue;
      }
      taken.push_back(box);
      draw->AddRectFilled({x - 3, y - 2}, {x + extent.x + 3, y + extent.y + 2},
                          IM_COL32(8, 10, 14, 170), 3.0f);
      draw->AddText(font, tag_text, {x, y}, IM_COL32(240, 240, 240, 255), tag.c_str());
    }
  }

  void DrawFeed(ImGuiIO& io, ImFont* font, ImDrawList* draw) {
    const std::vector<FeedLine> lines = VisibleLines();
    if (lines.empty()) {
      return;
    }
    float y = io.DisplaySize.y * 0.30f;
    const float x = io.DisplaySize.x * 0.02f;
    for (const FeedLine& line : lines) {
      const bool grey = !line.to_player;
      // Between AI drivers: smaller, dimmer, and grey.
      const float scale = io.DisplaySize.y / 1080.0f * (grey ? 0.72f : 1.0f);
      const float icon = 40.0f * scale;
      const float pad = 8.0f * scale;
      const float gap = 6.0f * scale;
      const float row = icon + 2.0f * pad;
      // The game's fonts: the name in its bold condensed face, the words in its medium one.
      Text* label_text = TextFor(Face::kCondensed, 34.0f * scale);
      Text* words_text = TextFor(Face::kMedium, 28.0f * scale);
      if (!label_text || !words_text) {
        label_text = words_text = nullptr;
      }
      const std::string label = DriverLabel(line.name, line.position);
      if (label_text) {
        Prepare(*label_text, label);
        Prepare(*words_text, line.text);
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
      const auto alpha = [&](float a) {
        return int(255.0f * a * line.alpha * (grey ? 0.8f : 1.0f));
      };
      const float label_width = std::max(measure(label_text, label), text_size * 1.4f);
      const float words_width = measure(words_text, line.text);
      const float width = pad + label_width + pad + icon + pad + words_width + pad * 1.5f;
      draw->AddRectFilled({x, y}, {x + width, y + row}, IM_COL32(10, 12, 16, alpha(0.62f)),
                          6.0f * scale);
      // The driver's name (or race position) on their car's colour, grey between others.
      const uint32_t car_color = grey ? 0xAAAAAAu : (line.color ? line.color : 0xFAC81Eu);
      draw->AddRectFilled({x, y}, {x + pad + label_width + pad * 0.5f, y + row},
                          Rgb(car_color, alpha(0.92f)), 6.0f * scale,
                          ImDrawFlags_RoundCornersLeft);
      if (line.friendly && !line.rival && !grey) {
        // A friend's row: a green frame and a handshake after the words.
        draw->AddRect({x - 2.0f * scale, y - 2.0f * scale}, {x + width + 2.0f * scale, y + row + 2.0f * scale},
                      IM_COL32(60, 190, 90, alpha(0.95f)), 7.0f * scale, 0, 2.0f * scale);
        DrawImage(draw, "1f91d", false, {x + width + 6.0f * scale, y + pad},
                  {x + width + 6.0f * scale + icon, y + pad + icon}, alpha(1.0f));
      }
      if (line.rival && !grey) {
        // A rival's row: a white double frame and a dagger after the words.
        draw->AddRect({x - 2.0f * scale, y - 2.0f * scale}, {x + width + 2.0f * scale, y + row + 2.0f * scale},
                      IM_COL32(255, 255, 255, alpha(0.95f)), 7.0f * scale, 0, 2.0f * scale);
        draw->AddRect({x + 1.0f * scale, y + 1.0f * scale}, {x + width - 1.0f * scale, y + row - 1.0f * scale},
                      Rgb(car_color, alpha(1.0f)), 6.0f * scale, 0, 2.0f * scale);
        DrawImage(draw, "1f5e1", false, {x + width + 6.0f * scale, y + pad},
                  {x + width + 6.0f * scale + icon, y + pad + icon}, alpha(1.0f));
      }
      const float label_x = x + pad + (label_width - measure(label_text, label)) * 0.5f;
      const ImU32 label_color = DarkTextOn(car_color) ? IM_COL32(10, 12, 16, alpha(1.0f))
                                                      : IM_COL32(255, 255, 255, alpha(1.0f));
      if (label_text) {
        DrawGameText(draw, *label_text, label, label_x, baseline(label_text, y), label_color);
      } else {
        draw->AddText(font, text_size, {label_x, baseline(nullptr, y)}, label_color,
                      label.c_str());
      }
      float cursor = x + pad + label_width + pad;
      DrawImage(draw, CodeOf(line.emoji_code, line.emoji), grey, {cursor, y + pad},
                {cursor + icon, y + pad + icon}, alpha(1.0f));
      cursor += icon + pad;
      const ImU32 words_color =
          grey ? IM_COL32(190, 190, 190, alpha(1.0f)) : IM_COL32(245, 245, 245, alpha(1.0f));
      if (words_text) {
        DrawGameText(draw, *words_text, line.text, cursor, baseline(words_text, y), words_color);
      } else {
        draw->AddText(font, text_size, {cursor, baseline(nullptr, y)}, words_color,
                      line.text.c_str());
      }
      y += row + gap;
    }
  }

  // The player's reputation: a small panel over the feed, a bar from dirty to clean.
  void DrawReputation(ImGuiIO& io, ImFont* font, ImDrawList* draw) {
    const std::optional<ReputationShown> shown = VisibleReputation();
    if (!shown) {
      return;
    }
    const float scale = io.DisplaySize.y / 1080.0f;
    const auto alpha = [&](float a) { return int(255.0f * a * shown->alpha); };
    const std::string_view label_view = Reputation::Label(shown->score);
    const std::string label(label_view);
    const std::string title = "REPUTATION";
    const std::string change =
        shown->change == 0.0f ? std::string() : std::format("{:+.0f}", shown->change);
    const ImU32 color = label_view == "CLEAN"   ? IM_COL32(90, 205, 95, alpha(1.0f))
                        : label_view == "FAIR"  ? IM_COL32(250, 200, 30, alpha(1.0f))
                        : label_view == "ROUGH" ? IM_COL32(240, 130, 40, alpha(1.0f))
                                                : IM_COL32(225, 55, 50, alpha(1.0f));
    Text* const label_face_small = TextFor(Face::kMedium, 20.0f * scale);
    Text* const label_face_big = TextFor(Face::kCondensed, 32.0f * scale);
    const bool game_fonts = label_face_small && label_face_big;
    if (game_fonts) {
      Prepare(*label_face_small, title);
      Prepare(*label_face_big, label + change + " ");
    }
    const float pad = 10.0f * scale;
    const float width = 300.0f * scale;
    const float height = 62.0f * scale;
    const float x = io.DisplaySize.x * 0.02f;
    const float y = io.DisplaySize.y * 0.30f - height - 10.0f * scale;
    draw->AddRectFilled({x, y}, {x + width, y + height}, IM_COL32(10, 12, 16, alpha(0.62f)),
                        6.0f * scale);
    const float baseline = y + 32.0f * scale;
    const auto text = [&](Text* face, float size, const std::string& string, float left,
                          ImU32 text_color) {
      if (game_fonts) {
        return DrawGameText(draw, *face, string, left, baseline, text_color);
      }
      draw->AddText(font, size, {left, baseline - size * 0.8f}, text_color, string.c_str());
      return font->CalcTextSizeA(size, 1e9f, 0.0f, string.c_str()).x;
    };
    text(label_face_small, 20.0f * scale, title, x + pad, IM_COL32(200, 200, 200, alpha(0.9f)));
    // The label and the latest change at the right.
    const auto measure = [&](Text* face, float size, const std::string& string) {
      return game_fonts ? face->atlas->Measure(hostui::DecodeUtf8(string))
                        : font->CalcTextSizeA(size, 1e9f, 0.0f, string.c_str()).x;
    };
    const float change_width = change.empty() ? 0.0f : measure(label_face_big, 32.0f * scale, change);
    float right = x + width - pad;
    if (!change.empty()) {
      text(label_face_big, 32.0f * scale, change, right - change_width,
           shown->change > 0 ? IM_COL32(90, 205, 95, alpha(1.0f))
                             : IM_COL32(225, 55, 50, alpha(1.0f)));
      right -= change_width + 8.0f * scale;
    }
    text(label_face_big, 32.0f * scale, label, right - measure(label_face_big, 32.0f * scale, label), color);
    // The bar: dirty at the left, clean at the right, the middle marked.
    const float bar_left = x + pad;
    const float bar_right = x + width - pad;
    const float bar_top = y + height - 18.0f * scale;
    const float bar_bottom = bar_top + 8.0f * scale;
    const float middle = (bar_left + bar_right) * 0.5f;
    const float at = middle + (bar_right - bar_left) * 0.5f *
                                  std::clamp(shown->score / 100.0f, -1.0f, 1.0f);
    // The four ranges, shaded: DIRTY, ROUGH, FAIR, CLEAN.
    const auto bar_x = [&](float score) {
      return middle + (bar_right - bar_left) * 0.5f * (score / 100.0f);
    };
    const struct {
      float from, to;
      int r, g, b;
    } ranges[] = {{-100, -40, 225, 55, 50},
                  {-40, 0, 240, 130, 40},
                  {0, 40, 250, 200, 30},
                  {40, 100, 90, 205, 95}};
    for (const auto& range : ranges) {
      draw->AddRectFilled({bar_x(range.from), bar_top}, {bar_x(range.to), bar_bottom},
                          IM_COL32(range.r, range.g, range.b, alpha(0.45f)));
    }
    draw->AddRectFilled({middle - 1.0f * scale, bar_top - 3.0f * scale},
                        {middle + 1.0f * scale, bar_bottom + 3.0f * scale},
                        IM_COL32(230, 230, 230, alpha(0.8f)));
    draw->AddCircleFilled({at, (bar_top + bar_bottom) * 0.5f}, 7.0f * scale,
                          IM_COL32(10, 12, 16, alpha(0.9f)));
    draw->AddCircleFilled({at, (bar_top + bar_bottom) * 0.5f}, 5.0f * scale, color);
  }

  std::map<std::pair<std::string, bool>, std::unique_ptr<rex::ui::ImmediateTexture>> textures_;
};

}  // namespace

std::unique_ptr<rex::ui::ImGuiDialog> CreateOverlay(rex::ui::ImGuiDrawer* imgui_drawer,
                                                    rex::ui::ImmediateDrawer* immediate_drawer,
                                                    const std::filesystem::path& fonts_zip) {
  return std::make_unique<ReactionsOverlay>(imgui_drawer, immediate_drawer, fonts_zip);
}

// The AI section of the F3 overlay (mod_debug_menu.h), UI thread: the debug view's switch and
// the behaviour sliders, each multiplying one AI behaviour (before, a window beside the debug
// view). A slider's value is applied, and logged, when it is let go.
void DrawDebugSection() {
  static std::optional<Intensity> editing;
  bool debug = DebugOn();
  if (ImGui::Checkbox("Debug view (every driver's state; also the ] key)", &debug)) {
    ToggleDebug();
  }
  ImGui::SeparatorText("Behaviour intensity");
  Intensity intensity = editing ? *editing : GetIntensity();
  bool released = false, held = false;
  ImGui::TextUnformatted("x0 = off, x1 = normal, x3 = triple");
  for (const IntensitySlider& slider : kIntensitySliders) {
    ImGui::SetNextItemWidth(200.0f);
    ImGui::SliderFloat(slider.label, &(intensity.*slider.field), 0.0f, 3.0f, "x%.2f");
    released |= ImGui::IsItemDeactivatedAfterEdit();
    held |= ImGui::IsItemActive();
  }
  if (ImGui::Button("Reset all to x1")) {
    intensity = Intensity{};
    released = true;
  }
  if (released) {
    editing.reset();
    SetIntensity(intensity);
  } else if (held) {
    editing = intensity;
  } else {
    editing.reset();
  }
}

// The AI difficulty section of the F3 overlay, UI thread: every number the difficulty changes
// use, as sliders (for this session; the launcher's MODS page keeps the skill ones), and each
// driver's skill, torque and rubber band now.
void DrawDifficultySection() {
  struct Slider {
    const char* label;
    const char* name;
    float low, high;
    const char* format;
    float fallback;  // the default, for Reset
  };
  static constexpr Slider kSkill[] = {
      {"Skill floor", "fm4_ai_skill_floor", 0.0f, 1.2f, "%.2f", 0.8f},
      {"Skill x", "fm4_ai_skill_scale", 0.8f, 1.3f, "x%.2f", 1.0f},
      {"Torque cap", "fm4_ai_torque_cap", 1.0f, 3.0f, "x%.1f", 2.5f},
  };
  static constexpr Slider kBand[] = {
      {"Boost starts (s behind)", "fm4_ai_band_start", 0.0f, 5.0f, "%.1f s", 0.3f},
      {"Boost full (s behind)", "fm4_ai_band_full", 0.5f, 15.0f, "%.1f s", 4.0f},
      {"Boost skill at full", "fm4_ai_band_pace", 1.0f, 1.3f, "x%.2f", 1.08f},
      {"Ease off from (s ahead)", "fm4_ai_band_slow_from", 0.0f, 20.0f, "%.1f s", 3.0f},
      {"Ease off full (s ahead)", "fm4_ai_band_slow_full", 1.0f, 30.0f, "%.1f s", 10.0f},
      {"Eased-off skill", "fm4_ai_band_slow_pace", 0.5f, 1.0f, "x%.2f", 0.85f},
  };
  static constexpr Slider kMistakes[] = {
      {"Mistake chance (full stress)", "fm4_ai_mistake_chance", 0.0f, 1.0f, "%.2f", 0.45f},
      {"Early-braking skill", "fm4_ai_mistake_early_pace", 0.5f, 1.0f, "x%.2f", 0.85f},
      {"Early-braking time", "fm4_ai_mistake_early_seconds", 0.0f, 3.0f, "%.1f s", 0.8f},
  };
  const auto sliders = [](const auto& list) {
    for (const Slider& slider : list) {
      float value = std::strtof(rex::cvar::GetFlagByName(slider.name).c_str(), nullptr);
      ImGui::SetNextItemWidth(200.0f);
      if (ImGui::SliderFloat(slider.label, &value, slider.low, slider.high, slider.format)) {
        rex::cvar::SetFlagByName(slider.name, std::format("{}", value));
      }
      if (ImGui::IsItemDeactivatedAfterEdit()) {
        REXLOG_INFO("AI difficulty: {} = {}", slider.name, value);
      }
    }
  };
  ImGui::TextUnformatted("Changes apply at once, for this session.");
  ImGui::SeparatorText("Skill (braking and cornering) and torque");
  sliders(kSkill);
  ImGui::SeparatorText("Rubber band");
  sliders(kBand);
  bool slow = REXCVAR_GET(fm4_ai_band_slow_field);
  if (ImGui::Checkbox("Ease off when the player is far back (outside the top 3)", &slow)) {
    rex::cvar::SetFlagByName("fm4_ai_band_slow_field", slow ? "true" : "false");
  }
  ImGui::SeparatorText("Mistakes");
  sliders(kMistakes);
  if (ImGui::Button("Reset all to the defaults")) {
    const auto reset = [](const auto& list) {
      for (const Slider& slider : list) {
        rex::cvar::SetFlagByName(slider.name, std::format("{}", slider.fallback));
      }
    };
    reset(kSkill);
    reset(kBand);
    reset(kMistakes);
    rex::cvar::SetFlagByName("fm4_ai_band_slow_field", "true");
    REXLOG_INFO("AI difficulty: reset to the defaults");
  }

  ImGui::SeparatorText("Drivers now");
  const std::optional<DifficultyShown> shown = VisibleDifficulty();
  if (!shown || !shown->racing) {
    ImGui::TextUnformatted("No race running.");
    return;
  }
  ImGui::Text("Player P%d. Skill = braking share of grip held in the car (game's roll in "
              "brackets); torque = the car's factor now.", shown->player_position);
  constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                     ImGuiTableFlags_SizingFixedFit;
  if (ImGui::BeginTable("ai_difficulty", 9, kFlags)) {
    for (const char* header : {"Pos", "Driver", "Gap s", "Band", "Settings", "Braking",
                               "Cornering", "Torque", "Game resets"}) {
      ImGui::TableSetupColumn(header);
    }
    ImGui::TableHeadersRow();
    for (const DifficultyCar& car : shown->cars) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::Text("P%d%s", car.position, car.rival ? " R" : "");
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(car.name.empty() ? "?" : car.name.c_str());
      ImGui::TableNextColumn();
      ImGui::Text("%+.1f", car.gap);
      ImGui::TableNextColumn();
      ImGui::Text("s x%.2f t x%.1f", car.band_pace, car.band_torque);
      if (!car.linked) {
        ImGui::TableNextColumn();
        ImGui::TextUnformatted("(driver not found)");
        continue;
      }
      ImGui::TableNextColumn();
      ImGui::Text("s x%.2f t x%.1f", car.pace, car.torque);
      ImGui::TableNextColumn();
      ImGui::Text("%.2f (%.2f-%.2f)", car.held_braking, car.game_skill[0], car.game_skill[1]);
      ImGui::TableNextColumn();
      ImGui::Text("%.2f (%.2f-%.2f)", car.held_cornering, car.game_skill[2], car.game_skill[3]);
      ImGui::TableNextColumn();
      ImGui::Text("x%.2f", car.live_torque);
      ImGui::TableNextColumn();
      ImGui::Text("%u / %u", car.skill_resets, car.torque_resets);
    }
    ImGui::EndTable();
  }

  // The career season's receipt: where each driver's skill and torque come from.
  const bool season = std::ranges::any_of(
      shown->cars, [](const DifficultyCar& car) { return car.career.has_value(); });
  if (!season) {
    ImGui::TextUnformatted("Career season: not in this race.");
    return;
  }
  ImGui::SeparatorText("Career season, per driver");
  ImGui::TextUnformatted("base skill x learning x studied you x momentum x form x grudge x garage = "
                         "season skill; * = held at the cap.");
  if (ImGui::BeginTable("ai_career_receipt", 13, kFlags)) {
    for (const char* header : {"Driver", "Base skill", "Learning", "Studied", "Momentum", "Form",
                               "Grudge", "Garage", "Season skill", "Garage torque", "Aggression",
                               "Room", "Held"}) {
      ImGui::TableSetupColumn(header);
    }
    ImGui::TableHeadersRow();
    for (const DifficultyCar& car : shown->cars) {
      if (!car.career) {
        continue;
      }
      const DriverPlan& plan = *car.career;
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(plan.label.c_str());
      ImGui::TableNextColumn();
      ImGui::Text("%.2f-%.2f", car.game_skill[0], car.game_skill[1]);
      for (const float share : {plan.learning, plan.studied, plan.momentum, plan.hot, plan.grudge,
                                plan.upgrades}) {
        ImGui::TableNextColumn();
        ImGui::Text("x%.3f", 1.0f + share);
      }
      ImGui::TableNextColumn();
      ImGui::Text("x%.3f%s", plan.skill, plan.skill_capped ? "*" : "");
      ImGui::TableNextColumn();
      ImGui::Text("x%.2f%s", plan.torque, plan.torque_capped ? "*" : "");
      ImGui::TableNextColumn();
      ImGui::Text("+%.2f", plan.aggression);
      ImGui::TableNextColumn();
      ImGui::Text("-%.1f m", plan.room);
      ImGui::TableNextColumn();
      ImGui::Text("skill %.2f, torque x%.2f", car.held_braking, car.live_torque);
    }
    ImGui::EndTable();
  }
}

}  // namespace fm4_static_recomp::aireactions
