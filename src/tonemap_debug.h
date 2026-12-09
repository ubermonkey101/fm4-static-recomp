// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <memory>

#include "tonemap_adjust.h"

namespace rex::ui {
class ImGuiDialog;
class ImGuiDrawer;
}  // namespace rex::ui

namespace fm4_static_recomp::tonemapdebug {

// The tonemap debug window (F9, Rev 1), usable mid-race: a live exposure offset slider
// (fm4_exposure_offset, not saved; the GRAPHICS page saves it), the tonemap block each caller
// of the setter hands it, as the game made it and as adjusted, and an editor that overrides
// single floats of the block (fm4_tonemap_override).

// From the setter's hook, every call: the caller (lr) and its block. Cheap while the window
// is closed.
void NoteTonemapBlock(uint32_t caller, const TonemapBlock& game, const TonemapBlock& adjusted);

// Compare with the game (F10, or the window's checkbox): while on, the setter's hook leaves the
// block as the game made it (no exposure offset, no overrides); the settings stay as they are.
// For this session only.
bool ComparingWithGame();
void ToggleCompareWithGame();

std::unique_ptr<rex::ui::ImGuiDialog> CreateTonemapDialog(rex::ui::ImGuiDrawer* drawer);

}  // namespace fm4_static_recomp::tonemapdebug
