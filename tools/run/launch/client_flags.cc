// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch/client_flags.h"

#include <stdlib.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <optional>
#include <string>

#include "nightcap/config/fflags.h"
#include "nightcap/darwin/forcefeedback.h"
#if NIGHTCAP_HAS_VULKAN_GPUS
#include "nightcap/graphics/vulkan_gpus.h"
#endif

namespace nightcap::run {

void choose_renderer(const runtime::Environment& environment, config::Renderer renderer) {
    const std::optional<std::string_view> value = config::MetalVariable(renderer);
    if (!value || environment.Get("NIGHTCAP_METAL")) return;
    if (::setenv("NIGHTCAP_METAL", std::string(*value).c_str(), 0) == 0) {
        std::fprintf(stderr, "[nightcap] renderer: %s, from Settings\n", *value == "1" ? "Metal" : "OpenGL");
    }
}

bool follow_opengl_flag(const runtime::Environment& environment, const runtime::Paths& paths) {
    if (environment.Get("NIGHTCAP_METAL")) return false;
    const config::FflagsMergeResult merged = config::LoadAndMergeFflagsFile(paths.config_root() / "fflags.json");
    if (!merged) return false;
    const auto flags = config::ValidateFflags(merged.json);
    if (!flags || !config::PrefersOpenGl(*flags)) return false;
    return ::setenv("NIGHTCAP_METAL", "0", 1) == 0;
}

void fall_back_to_opengl([[maybe_unused]] const runtime::Environment& environment) {
#if NIGHTCAP_HAS_VULKAN_GPUS
    if (environment.Get("NIGHTCAP_METAL") || !darwin::metal_offered()) return;
    const auto started = std::chrono::steady_clock::now();
    const auto gpus = graphics::ListGpus();
    const auto spent =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
    std::string reason;
    if (!gpus) {
        reason = gpus.error().message;
    } else if (std::ranges::none_of(*gpus, [](const graphics::DeviceCandidate& gpu) {
                   return gpu.usable && gpu.type != VK_PHYSICAL_DEVICE_TYPE_CPU;
               })) {
        reason = "no GPU here has Vulkan 1.3";
    } else {
        return;
    }
    if (::setenv("NIGHTCAP_METAL", "0", 1) != 0) return;
    std::fprintf(stderr, "[nightcap] renderer: OpenGL, since %s (%lld ms)\n", reason.c_str(),
                 static_cast<long long>(spent));
#endif
}

}
