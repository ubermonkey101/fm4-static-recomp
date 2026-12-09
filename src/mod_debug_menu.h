// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <functional>
#include <string>

namespace rex::ui {
class ImGuiDrawer;
}  // namespace rex::ui

// The mods' debug sections, inside the SDK's debug overlay (F3, bind_debug_overlay): one
// collapsing header per mod under the overlay's frame numbers, and only for a mod that is on.
// The overlay is the SDK's own window ("Debug##overlay"); the sections are added to it at the
// end of every ImGui frame in which the SDK drew it, so they come and go with F3 and the
// overlay keeps its own place, size and numbers.
namespace fm4_static_recomp::moddebug {

// `shown` says whether the mod is on (any thread); `draw` fills its section (UI thread, inside
// the overlay's window, with ImGui's ID stack pushed for the section). `opened` runs when the
// section comes on screen after being off it, to take the mod's current settings.
void AddSection(std::string title, std::function<bool()> shown, std::function<void()> draw,
                std::function<void()> opened = {});

// On the UI thread, once the app's ImGui drawer exists. `visible_changed` runs on the UI
// thread when sections appear in or leave the overlay: the app frees the cursor while they
// are on screen, as for a dialog that takes clicks.
void Install(rex::ui::ImGuiDrawer* drawer, std::function<void(bool)> visible_changed);
void Uninstall();

// From the game thread every tick: a stale "visible" (the overlay closed with no other dialog
// left, so ImGui stopped drawing) is put right. Returns true when it changed.
bool ExpireIfNotDrawn();
// UI thread: whether sections are on screen, as last drawn.
bool Visible();

}  // namespace fm4_static_recomp::moddebug
