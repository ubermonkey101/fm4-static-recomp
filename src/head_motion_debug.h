// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>

namespace rex::ui {
class ImGuiDialog;
class ImGuiDrawer;
}  // namespace rex::ui

// The head motion mod in the game (Rev 1): finds every camera view's motion layers after the
// game parses Media\Camera\CameraPhysics.xml (FollowCam, FollowCam2, DriverCam, Hood, BumperHigh),
// keeps them as the file made them, and
// writes them back as the head motion window's (backslash key) intensities make them, live. Logs
// "Head motion" lines.
namespace fm4_static_recomp::headmotion {

// Where the window saves every view's settings (head_motion.ini beside graphics.toml); loads them.
void SetSettingsPath(const std::filesystem::path& path);
// Reads the game's own camera layers (Media\Camera: the CameraPhysics.xml the installer kept as
// .head-motion-original, else CameraPhysics.xml; and CameraPhysicsSansEffects.xml): what a view
// that is off gets back.
void SetGameFolder(const std::filesystem::path& game);

// From the camera physics loader's hooks: the file it opens (guest string), and each section it
// parses (the section's layer vector, its index in FollowCam, FollowCam2, DriverCam, ...), then
// that the section is done.
void NoteCameraPhysicsFile(uint32_t path_address);
void NoteCameraPhysicsSection(uint32_t layer_vector, uint32_t section);
void NoteCameraPhysicsSectionDone();

// Once per main loop tick, on the game thread: takes the layers in after a parse and applies
// changed intensities.
void Tick();

// From the layer evaluator (sub_82345D10) after it summed a camera's outputs, before it clamps
// them: `sums` is the camera's layer vector (camera + 0x20). For each view's camera: its horizon
// correction, from the car body's attitude.
void OnCameraPhysicsSummed(uint32_t sums);

std::unique_ptr<rex::ui::ImGuiDialog> CreateHeadMotionDialog(rex::ui::ImGuiDrawer* drawer);

}  // namespace fm4_static_recomp::headmotion
