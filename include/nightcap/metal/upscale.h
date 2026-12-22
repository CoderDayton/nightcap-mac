// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_METAL_UPSCALE_H_
#define NIGHTCAP_METAL_UPSCALE_H_

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string_view>

#include "nightcap/upscale/kind.h"

namespace nightcap::metal {

// With the client's render scale below 100%, `kind` upscales the 3D scene
// in place of the client's bilinear stretch. Off by default.
// `give_up` runs once, from a render thread, when the scaled scene keeps
// reaching the screen without the upscaler: the caller puts the scale back
// to 100%.
void SetSceneUpscaling(bool on, upscale::UpscalerKind kind, std::function<void()> give_up = {});
// With the 3D scene at the window's size, `kind` anti-aliases it in place of
// the client's plain copy to the screen. SceneUpscaling() is then on too.
void SetSceneAntiAliasing(upscale::UpscalerKind kind);
bool SceneUpscaling();
bool SceneAntiAliasing();
// Needs no jitter; SetSceneSharpness's strength applies to its result.
void SetSceneSmaa(bool on);
bool SceneSmaa();
// The upscaler last chosen, for the log.
const char* SceneUpscalerName();
const char* SceneEffectName();
// Turns it off and runs `give_up` now, when the client cannot reach it at all.
void StopSceneUpscaling(std::string_view why);
// SA-RCAS strength for the 3D world, 0 (off) to 1: on the upscaler's result,
// or without one on the scene at its own size.
void SetSceneSharpness(float sharpness);
// Whether SA-RCAS alone sharpens the 3D world.
bool SceneSharpening();
// On unless NIGHTCAP_CHARACTER_MOTION=0. The upscaler or TAA gets the real motion of
// the characters nearest the camera, in place of its guess from the camera alone.
void SetSceneCharacterMotion(bool on);
bool SceneCharacterMotion();
// Render targets the 3D world draws to are made at `percent` of the size the
// client asks for; 100 makes them at full size. Applies to targets made after.
void SetSceneRenderScale(int percent);
// The window's drawable size, which the client sizes its 3D render targets from.
// Set it whenever the client sizes its layer, before the layer makes a drawable.
void NoteScreenSize(std::uint32_t width, std::uint32_t height);
// Reads which of `pack`'s shaders are the ambient occlusion passes, whose sizes follow the render scale.
void LoadScaledShaders(const std::filesystem::path& pack);

}

#endif
