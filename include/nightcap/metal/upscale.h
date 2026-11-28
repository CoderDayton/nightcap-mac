// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_METAL_UPSCALE_H_
#define NIGHTCAP_METAL_UPSCALE_H_

#include <functional>
#include <string_view>

namespace nightcap::metal {

// With the client's render scale below 100%, SGSR 2 upscales the 3D scene
// in place of the client's bilinear stretch. Off by default.
// `give_up` runs once, from a render thread, when the scaled scene keeps
// reaching the screen without SGSR 2: the caller puts the scale back to 100%.
void SetSceneUpscaling(bool on, std::function<void()> give_up = {});
bool SceneUpscaling();
// Turns it off and runs `give_up` now, when the client cannot reach it at all.
void StopSceneUpscaling(std::string_view why);
// SA-RCAS strength for SGSR 2's result, 0 (off) to 1.
void SetSceneSharpness(float sharpness);

}

#endif
