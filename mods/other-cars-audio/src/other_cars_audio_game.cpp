// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// The other cars' volume mod's game side: the hooks in the cars' audio update, the FMOD mixer and
// the AUDIO options page (config/rexglue/analysis/fragments-rev1.toml). Every address is Rev 1's.
#include "other_cars_audio.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <initializer_list>
#include <mutex>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include "config/host_config.h"

REXCVAR_DEFINE_INT32(fm4_other_cars_volume, 100, "Forza Motorsport 4",
                     "Other cars' volume mod (Rev 1): how loud the other cars are, in percent of "
                     "the game's own volume (100 to 400), until it is set in the game's AUDIO "
                     "options");

namespace fm4_static_recomp::otheraudio {
namespace {

// The cars' audio update: is this the car the camera follows?
constexpr uint32_t kCarIsFocus = 521;
// A sound group's wrapper: its FMOD group and the volume it was last given.
constexpr uint32_t kWrapperGroup = 4;
constexpr uint32_t kWrapperVolume = 12;
// An FMOD channel group: its own volume and that times its parents'.
constexpr uint32_t kGroupVolume = 64;
constexpr uint32_t kGroupEffective = 68;
constexpr uint32_t kGroupUpdate = 0x822E2628;  // (group): the effective volumes below it
// A mixer voice: its channel, the channel's group; the connection's mix level.
constexpr uint32_t kVoiceChannel = 16;
constexpr uint32_t kChannelGroup = 112;
constexpr uint32_t kConnectionMix = 148;
constexpr uint32_t kConnectionUpdate = 0x822E9C60;  // (connection): its speaker levels

// The scene files' names, as the scene tables point to them: the audio page's, and the
// multiscreen setup's, whose layout has four choices and two sliders.
constexpr uint32_t kAudioSceneName = 0x82030114;
constexpr uint32_t kTwoSliderSceneName = 0x8202FBF8;
// Whether the page has no SUBTITLES choice (asked of the language object), so four choices.
constexpr uint32_t kHidesSubtitles = 0x829AE250;
constexpr uint32_t kLanguagePointer = 0x82DC3854;

// CAudioOptionsBasic.
constexpr uint32_t kScenePresentation = 8;
constexpr uint32_t kSceneRoot = 92;
constexpr uint32_t kSceneDescription = 368;  // the description text's element, its presentation
constexpr uint32_t kFindElement = 0x82998480;  // (bridge, from, path, 0)
constexpr uint32_t kElementNode = 4;  // an element's node in the rendered scene
constexpr uint32_t kNodeOpacity = 224;
constexpr uint32_t kNodeFlags = 248;
constexpr uint32_t kNodeChanged = 0x50;
constexpr uint32_t kSceneItems = 360;
constexpr uint32_t kItemsBegin = 24;
constexpr uint32_t kItemsEnd = 28;
constexpr uint32_t kMakeSlider = 0x824ECFF0;   // (scene): a slider item, the master volume's
constexpr uint32_t kPushItem = 0x828B5AA8;     // (vector, item pointer's address)
constexpr uint32_t kMakeString = 0x822B1A18;   // (out, table name, key)
constexpr uint32_t kAssignString = 0x826D3250;  // (string, from)
constexpr uint32_t kMyProfileTable = 0x820113F0;
// CSliderDataItem; its numbers are doubles.
constexpr uint32_t kSliderMin = 8;
constexpr uint32_t kSliderMax = 16;
constexpr uint32_t kSliderStep = 24;
constexpr uint32_t kSliderValue = 32;
constexpr uint32_t kSliderPage = 40;
constexpr uint32_t kSliderLabel = 48;
constexpr uint32_t kSliderId = 56;
constexpr uint32_t kOtherCarsId = 100;

// Keys no string table of the game has.
constexpr uint16_t kLabelKey = 0x715B;
constexpr uint16_t kDescriptionKey = 0x715C;
constexpr uint16_t kHeadingKey = 0x715D;
// Where the game keeps the keys of IDS_MultiscreenSetup and IDS_Angle (the borrowed layout's
// title and its sliders' heading) and of IDS_AudioOptions.
constexpr uint32_t kMultiscreenTitleKey = 0x82DE0D70;
constexpr uint32_t kAngleKey = 0x82DDF9A0;
constexpr uint32_t kAudioTitleKey = 0x82DE12C0;

std::atomic<int> g_percent{100};
std::mutex g_file_mutex;
std::filesystem::path g_path;
int g_saved = 0;  // 0: never

// The audio page was the last scene made, on the two-slider layout.
std::atomic<bool> g_swapped{false};
// The open audio page that has our slider (game thread), and the setting when it opened.
uint32_t g_scene = 0;
int g_opened_percent = 100;
bool g_describe_other_cars = false;
uint32_t g_column = 0;  // the description column's element

uint32_t Load(const uint8_t* base, uint32_t address) {
  return rex::memory::load_and_swap<uint32_t>(base + address);
}
void Store(uint8_t* base, uint32_t address, uint32_t value) {
  rex::memory::store_and_swap<uint32_t>(base + address, value);
}
float LoadFloat(const uint8_t* base, uint32_t address) {
  return std::bit_cast<float>(Load(base, address));
}
void StoreFloat(uint8_t* base, uint32_t address, float value) {
  Store(base, address, std::bit_cast<uint32_t>(value));
}
double LoadDouble(const uint8_t* base, uint32_t address) {
  return std::bit_cast<double>(rex::memory::load_and_swap<uint64_t>(base + address));
}
void StoreDouble(uint8_t* base, uint32_t address, double value) {
  rex::memory::store_and_swap<uint64_t>(base + address, std::bit_cast<uint64_t>(value));
}

// Calls a guest function on a copy of the live context, below the hooked frame's stack, as
// game_hooks.cpp's CallGuest does.
uint32_t Call(PPCContext& ctx, uint8_t* base, const PPCRegister& r1, uint32_t address,
              std::initializer_list<uint32_t> args) {
  PPCFunc* const function = rex::runtime::ResolveIndirectFunction(address);
  if (!function) {
    return 0;
  }
  const uint32_t saved_csr = ctx.fpscr.csr;
  PPCContext nested = ctx;
  nested.dispatch_address = 0;
  nested.lr = 0;
  nested.r1.u32 = r1.u32 - 0x70;
  PPCRegister* const registers[] = {&nested.r3, &nested.r4, &nested.r5, &nested.r6};
  size_t index = 0;
  for (const uint32_t arg : args) {
    registers[index++]->u64 = arg;
  }
  function(nested, base);
  ctx.fpscr.csr = saved_csr;
  ctx.fpscr.setcsr(saved_csr);
  return nested.r3.u32;
}

// A NUL-terminated big-endian UTF-16 copy of the text on the system heap.
uint32_t GuestText(std::u16string_view text) {
  auto* const memory = rex::system::kernel_state()->memory();
  const uint32_t address = memory->SystemHeapAlloc(uint32_t(2 * (text.size() + 1)));
  uint8_t* const host = memory->virtual_membase() + address;
  for (size_t i = 0; i <= text.size(); ++i) {
    rex::memory::store_and_swap<uint16_t>(host + 2 * i, i < text.size() ? text[i] : 0);
  }
  return address;
}

// A NUL-terminated copy of the text on the system heap.
uint32_t GuestChars(std::string_view text) {
  auto* const memory = rex::system::kernel_state()->memory();
  const uint32_t address = memory->SystemHeapAlloc(uint32_t(text.size() + 1));
  uint8_t* const host = memory->virtual_membase() + address;
  std::copy(text.begin(), text.end(), host);
  host[text.size()] = 0;
  return address;
}

// The element at the path in the scene, or 0.
uint32_t FindElement(PPCContext& ctx, uint8_t* base, const PPCRegister& r1, uint32_t scene,
                     uint32_t path) {
  const uint32_t presentation = Load(base, scene + kScenePresentation);
  const uint32_t bridge =
      Call(ctx, base, r1, Load(base, Load(base, presentation) + 28), {presentation});
  return Call(ctx, base, r1, kFindElement, {bridge, Load(base, scene + kSceneRoot), path, 0});
}

// The two-slider layout has the audio page's description column too, but fully transparent.
void ShowDescription(uint8_t* base) {
  const uint32_t node = g_column ? Load(base, g_column + kElementNode) : 0;
  if (node) {
    StoreFloat(base, node + kNodeOpacity, 1.0f);
    Store(base, node + kNodeFlags, Load(base, node + kNodeFlags) | kNodeChanged);
  }
}

// The page finds its description text by name, and the two-slider layout has the same text but
// not the name: by its place instead, which is the same in both.
void FindDescription(PPCContext& ctx, uint8_t* base, const PPCRegister& r1, uint32_t scene) {
  if (Load(base, scene + kSceneDescription)) {
    return;
  }
  static const uint32_t path =
      GuestChars("parent.Layer.Group_BLADE.Group_LINES.Description.TEXT_DESCRIPTION");
  const uint32_t element = FindElement(ctx, base, r1, scene, path);
  if (!element) {
    REXLOG_ERROR("Other cars' volume: the audio page's description text was not found");
    return;
  }
  Store(base, scene + kSceneDescription, element);
  Store(base, scene + kSceneDescription + 4, Load(base, scene + kScenePresentation));
}

uint32_t ItemsBegin(const uint8_t* base, uint32_t scene) {
  return Load(base, Load(base, scene + kSceneItems) + kItemsBegin);
}

// Moves the master volume's item between the game's place (first) and its row.
void ShowMasterFirst(uint8_t* base, uint32_t scene, bool first) {
  const uint32_t items = ItemsBegin(base, scene);
  std::array<uint32_t, kGameItems> order;
  for (uint32_t i = 0; i < kGameItems; ++i) {
    order[i] = Load(base, items + 4 * i);
  }
  if (first) {
    std::rotate(order.begin(), order.end() - 1, order.end());
  } else {
    std::rotate(order.begin(), order.begin() + 1, order.end());
  }
  for (uint32_t i = 0; i < kGameItems; ++i) {
    Store(base, items + 4 * i, order[i]);
  }
}

void Save() {
  const std::lock_guard lock(g_file_mutex);
  const int percent = g_percent;
  if (g_path.empty() || percent == g_saved) {
    return;
  }
  const std::string text = config::ReadFile(g_path).value_or(std::string());
  if (config::WriteAtomically(g_path, FormatSettings(text, percent))) {
    g_saved = percent;
    REXLOG_INFO("Other cars' volume: {} % saved", percent);
  } else {
    REXLOG_WARN("Other cars' volume: cannot write {}", g_path.string());
  }
}

}  // namespace

void SetSettingsPath(const std::filesystem::path& path) {
  const std::lock_guard lock(g_file_mutex);
  g_path = path;
  std::optional<int> saved;
  if (const auto text = config::ReadFile(path)) {
    saved = ParseSettings(*text);
  }
  g_saved = saved.value_or(0);
  g_percent = saved.value_or(ClampPercent(REXCVAR_GET(fm4_other_cars_volume)));
  REXLOG_INFO("Other cars' volume: {} %", g_percent.load());
}

int Percent() { return g_percent.load(std::memory_order_relaxed); }

void SetPercent(double percent) { g_percent = ClampPercent(percent); }

uint32_t OwnText(uint16_t key) {
  switch (key) {
    case kLabelKey: {
      static const uint32_t text = GuestText(u"OTHER CARS VOLUME");
      return text;
    }
    case kDescriptionKey: {
      static const uint32_t text = GuestText(
          u"How loud the other cars are. 100 is the game's own volume; turn it up to hear more "
          u"easily who is close to you.");
      return text;
    }
    case kHeadingKey: {
      static const uint32_t text = GuestText(u"VOLUME");
      return text;
    }
    default:
      return 0;
  }
}

uint16_t SceneTextKey(const uint8_t* base, uint16_t key) {
  if (!g_swapped.load(std::memory_order_relaxed)) {
    return key;
  }
  if (key == uint16_t(Load(base, kMultiscreenTitleKey))) {
    return uint16_t(Load(base, kAudioTitleKey));
  }
  return key == uint16_t(Load(base, kAngleKey)) ? kHeadingKey : key;
}

}  // namespace fm4_static_recomp::otheraudio

using namespace fm4_static_recomp::otheraudio;

// --- The volume ---

// A car's update sets its sounds' group volume (r3 = the group's wrapper, f1; r22 = the update's
// parameters). The game stops at 1; another car's group goes past it.
bool Fm4OtherCarsVolume(PPCContext& ctx, uint8_t* base, PPCRegister& r1, PPCRegister& r3,
                        PPCRegister& r22, PPCRegister& f1) {
  const int percent = Percent();
  if (percent == 100 || base[r22.u32 + kCarIsFocus]) {
    return false;
  }
  const uint32_t wrapper = r3.u32;
  const uint32_t group = Load(base, wrapper + kWrapperGroup);
  if (!group) {
    return false;
  }
  const float volume = float(std::clamp(f1.f64, 0.0, 1.0));
  StoreFloat(base, wrapper + kWrapperVolume, volume);
  StoreFloat(base, group + kGroupVolume, volume * float(percent) / 100.0f);
  Call(ctx, base, r1, kGroupUpdate, {group});
  return true;
}

// The mixer gives a voice (r31) its level (f1) through its connection (r3), which stops at 1.
// Only voices below a boosted group go past it.
bool Fm4OtherCarsMix(PPCContext& ctx, uint8_t* base, PPCRegister& r1, PPCRegister& r3,
                     PPCRegister& r31, PPCRegister& f1) {
  if (!(f1.f64 > 1.0)) {
    return false;
  }
  const uint32_t channel = Load(base, r31.u32 + kVoiceChannel);
  const uint32_t group = Load(base, channel + kChannelGroup);
  if (!group || !(LoadFloat(base, group + kGroupEffective) > 1.0f)) {
    return false;
  }
  const float level = float(std::min(f1.f64, kMaxPercent / 100.0));
  if (LoadFloat(base, r3.u32 + kConnectionMix) != level) {
    StoreFloat(base, r3.u32 + kConnectionMix, level);
    Call(ctx, base, r1, kConnectionUpdate, {r3.u32});
  }
  return true;
}

// --- The AUDIO options page ---

// A scene is being made from the file named in r29.
void Fm4SceneCreate(PPCContext& ctx, uint8_t* base, PPCRegister& r1, PPCRegister& r29) {
  bool swapped = false;
  if (r29.u32 == kAudioSceneName) {
    const uint32_t language = Load(base, kLanguagePointer);
    swapped = language && uint8_t(Call(ctx, base, r1, kHidesSubtitles, {language}));
    if (swapped) {
      r29.u64 = kTwoSliderSceneName;
    } else {
      REXLOG_INFO("Other cars' volume: no slider, the audio page has a subtitles choice");
    }
  }
  g_swapped = swapped;
}

// A scene's file is looked up by its name (r5), to load it ahead.
void Fm4ScenePath(PPCContext& ctx, uint8_t* base, PPCRegister& r1, PPCRegister& r5) {
  if (r5.u32 != kAudioSceneName) {
    return;
  }
  const uint32_t language = Load(base, kLanguagePointer);
  if (language && uint8_t(Call(ctx, base, r1, kHidesSubtitles, {language}))) {
    r5.u64 = kTwoSliderSceneName;
  }
}

// The page (r31) has made its items and shows them next: ours joins them.
void Fm4AudioMenuItems(PPCContext& ctx, uint8_t* base, PPCRegister& r1, PPCRegister& r31) {
  g_scene = 0;
  g_column = 0;
  const uint32_t scene = r31.u32;
  if (g_swapped) {
    FindDescription(ctx, base, r1, scene);
    static const uint32_t column = GuestChars("parent.Layer.Group_BLADE.Group_LINES");
    g_column = FindElement(ctx, base, r1, scene, column);
    ShowDescription(base);
  }
  const uint32_t items = Load(base, scene + kSceneItems);
  const uint32_t count = (Load(base, items + kItemsEnd) - Load(base, items + kItemsBegin)) / 4;
  if (!g_swapped || count != kGameItems) {
    return;
  }
  const uint32_t item = Call(ctx, base, r1, kMakeSlider, {scene});
  if (!item) {
    return;
  }
  StoreDouble(base, item + kSliderMin, kMinPercent);
  StoreDouble(base, item + kSliderMax, kMaxPercent);
  StoreDouble(base, item + kSliderStep, kStepPercent);
  StoreDouble(base, item + kSliderPage, kPagePercent);
  StoreDouble(base, item + kSliderValue, Percent());
  Store(base, item + kSliderId, kOtherCarsId);
  // A word of the page's frame that its strings before this were built in.
  const uint32_t scratch = r1.u32 + 92;
  Call(ctx, base, r1, kMakeString, {scratch, kMyProfileTable, kLabelKey});
  Call(ctx, base, r1, kAssignString, {item + kSliderLabel, scratch});
  if (const uint32_t string = Load(base, scratch)) {
    Call(ctx, base, r1, Load(base, Load(base, string) + 8), {string});
  }
  Store(base, scratch, item);
  Call(ctx, base, r1, kPushItem, {items + kItemsBegin, scratch});
  ShowMasterFirst(base, scene, false);
  g_scene = scene;
  g_opened_percent = Percent();
}

// The page (r3) reads its values from the profile, the master volume's into the first item.
void Fm4AudioMenuRefresh(PPCContext&, uint8_t* base, PPCRegister& r3) {
  if (g_scene && r3.u32 == g_scene) {
    ShowMasterFirst(base, g_scene, true);
  }
}

// It has read them (r29 = the page) and tells its list next.
void Fm4AudioMenuRefreshed(PPCContext&, uint8_t* base, PPCRegister& r29) {
  if (g_scene && r29.u32 == g_scene) {
    ShowMasterFirst(base, g_scene, false);
    StoreDouble(base, Load(base, ItemsBegin(base, g_scene) + 4 * kOtherCarsRow) + kSliderValue,
                Percent());
  }
}

// A slider of the page (r31) moved: r5 = the control, r6 = its value.
bool Fm4AudioMenuSlider(PPCContext&, uint8_t* base, PPCRegister& r5, PPCRegister& r6,
                        PPCRegister& r31) {
  if (!g_scene || r31.u32 != g_scene || !r5.u32 || !r6.u32 ||
      Load(base, r5.u32 + 4) != kOtherCarsId) {
    return false;
  }
  SetPercent(LoadDouble(base, r6.u32));
  return true;
}

// The row r3 was selected: its description. The game describes row 0 as the master volume and
// looks the others up by their index (r4).
bool Fm4AudioMenuSelect(PPCRegister& r3, PPCRegister& r4, PPCRegister& r31) {
  g_describe_other_cars = false;
  if (!g_scene || r31.u32 != g_scene) {
    return false;
  }
  ShowDescription(rex::system::kernel_state()->memory()->virtual_membase());
  const Row row = RowAt(r3.u32);
  if (row == Row::kChoice) {
    r4.u64 = r3.u32;
    return true;
  }
  g_describe_other_cars = row == Row::kOtherCars;
  r3.u64 = 0;
  return false;
}

// The master volume's description's string key is in r5.
void Fm4AudioMenuDescription(PPCRegister& r5) {
  if (g_describe_other_cars) {
    r5.u64 = kDescriptionKey;
  }
}

// A choice of the page (r31) changed: its item's place, one after its row in the game's order.
void Fm4AudioMenuChoice(PPCRegister& r4, PPCRegister& r31) {
  if (g_scene && r31.u32 == g_scene) {
    r4.u64 = r4.u32 - 1;
  }
}

// The changes are discarded.
void Fm4AudioMenuDiscard() {
  if (g_scene) {
    SetPercent(g_opened_percent);
  }
}

// The defaults are restored.
void Fm4AudioMenuDefaults() {
  if (g_scene) {
    SetPercent(kMinPercent);
  }
}

// The page (r3) goes away: its items as the game made them, for it to free.
void Fm4AudioMenuClose(PPCContext& ctx, uint8_t* base, PPCRegister& r1, PPCRegister& r3) {
  if (!g_scene || r3.u32 != g_scene) {
    return;
  }
  const uint32_t items = Load(base, g_scene + kSceneItems);
  ShowMasterFirst(base, g_scene, true);
  const uint32_t end = Load(base, items + kItemsEnd) - 4;
  const uint32_t item = Load(base, end);
  Store(base, items + kItemsEnd, end);
  Call(ctx, base, r1, Load(base, Load(base, item)), {item, 1});
  g_scene = 0;
  Save();
}
