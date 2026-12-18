// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NIGHTCAP_SRC_WINDOW_GL_UPSCALER_H_
#define NIGHTCAP_SRC_WINDOW_GL_UPSCALER_H_
struct SDL_Window;
namespace nightcap::window {
bool GlUpscalerEnabled() noexcept;
int GlRenderScalePercent() noexcept;
void ScaleGlExtent(int native_w, int native_h, int& scaled_w, int& scaled_h) noexcept;
void UpdateGlWindowSize(SDL_Window* window) noexcept;
unsigned EnsureGlUpscaleTarget() noexcept;
void UpscaleGlFrame(SDL_Window* window) noexcept;
}  // namespace nightcap::window
#endif
