// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <filesystem>

// The head motion mod in the game (Rev 1): finds every camera view's motion layers after the
// game parses Media\Camera\CameraPhysics.xml (FollowCam, FollowCam2, DriverCam, Hood, BumperHigh),
// keeps them as the file made them, and
// writes them back as the head motion section's (F3 overlay) intensities make them, live. Logs
// "Head motion" lines.
namespace fm4_static_recomp::headmotion {

// Where the section saves every view's settings (head_motion.ini beside graphics.toml); loads them.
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

// The head motion section of the F3 overlay (mod_debug_menu.h), UI thread: Reload when it comes
// on screen, Draw inside the overlay's window.
void ReloadDebugSection();
void DrawDebugSection();

}  // namespace fm4_static_recomp::headmotion
