// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

#include "nightcap/loader/host_library.h"
#include "nightcap/upscale/kind.h"

namespace nightcap::darwin {

inline constexpr std::string_view kForceFeedbackInstallName =
    "/System/Library/Frameworks/ForceFeedback.framework/Versions/A/ForceFeedback";
inline constexpr std::string_view kMetalInstallName = "/System/Library/Frameworks/Metal.framework/Versions/A/Metal";

// No service is a force-feedback device: IOKit publishes no HID services to name one.
loader::HostLibrary make_forcefeedback();
loader::HostLibrary make_metal();
// Whether the client is offered a Metal device: yes unless NIGHTCAP_METAL=0, or the build has no Vulkan path.
bool metal_offered();
void set_metal_encode_thread(bool on);
// `kind` in place of the client's upscale of a scene drawn below 100%;
// `give_up` runs once if it cannot take over (see metal::SetSceneUpscaling).
void set_metal_scene_upscaling(bool on, upscale::UpscalerKind kind, std::function<void()> give_up);
// The 3D world's render targets made at `percent` (see metal::SetSceneRenderScale).
// `pack`, the client's shaders_metal_osx.pack, names the ambient occlusion shaders whose sizes are rescaled.
void set_metal_render_scale(int percent, const std::filesystem::path& pack = {});
// `kind` anti-aliases the 3D world at full size (see metal::SetSceneAntiAliasing).
void set_metal_scene_anti_aliasing(upscale::UpscalerKind kind);
// SMAA on the 3D world at full size (see metal::SetSceneSmaa).
void set_metal_scene_smaa();
// 0 to 100 percent of SA-RCAS's full sharpening, with an upscaler or without.
void set_metal_scene_sharpness(int percent);
// 0 to 100 percent of each game's bloom intensity, from parts brighter than
// `threshold_percent` of white; `pack` is the client's shaders_metal_osx.pack.
void set_metal_bloom(int percent, int threshold_percent, const std::filesystem::path& pack);
// The GPU Metal renders on, by name; "auto" picks by type (see graphics::SetPreferredGpu).
void set_metal_gpu(const std::string& name);
// Readies host Vulkan drivers in the AppImage (see graphics::PrepareHostVulkanDrivers). It forks: call it
// before the process starts threads.
void prepare_metal_drivers();

}  // namespace nightcap::darwin
