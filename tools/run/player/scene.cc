// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "player/scene.h"

#include <cstdio>

#include "nightcap/config/load.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/forcefeedback.h"
#include "nightcap/upscale/kind.h"

namespace nightcap::run {

void set_up_scene(const config::GraphicsSettings& graphics, const std::filesystem::path& bundle) {
    nightcap::darwin::set_metal_gpu(graphics.gpu);
    // A scaled world without an upscaler is only the client's blurry stretch.
    const auto kind = graphics.upscaler == nightcap::config::Upscaler::kFsr3 ? nightcap::upscale::UpscalerKind::kFsr3
                                                                             : nightcap::upscale::UpscalerKind::kSgsr2;
    const char* const name = nightcap::upscale::UpscalerName(kind);
    const bool wanted = graphics.upscaler != nightcap::config::Upscaler::kOff && graphics.render_scale < 100;
    const bool metal = wanted && nightcap::darwin::metal_offered();
    if (wanted && !metal) std::fprintf(stderr, "[upscale] %s needs Metal; the 3D world is drawn at 100%%\n", name);
    // Metal makes the 3D world's render targets at the chosen scale; the client never sees it.
    const bool upscaling = metal;
    if (upscaling) {
        nightcap::darwin::set_metal_render_scale(graphics.render_scale,
                                                 bundle / "Contents/Resources/shaders/shaders_metal_osx.pack");
    }
    const int sharpness = nightcap::config::EffectiveSharpness(graphics);
    if (sharpness > 0 && !upscaling && !nightcap::darwin::metal_offered()) {
        std::fprintf(stderr, "[upscale] SA-RCAS needs Metal; the 3D world is not sharpened\n");
    }
    nightcap::darwin::set_metal_scene_sharpness(sharpness);
    const bool smoothing = graphics.upscaler == nightcap::config::Upscaler::kOff &&
                           graphics.anti_aliasing != nightcap::config::AntiAliasing::kOff;
    constexpr auto temporal = nightcap::upscale::UpscalerKind::kTaa;
    const bool smaa = graphics.anti_aliasing == nightcap::config::AntiAliasing::kSmaa;
    const char* const smoother = smaa ? "SMAA" : nightcap::upscale::UpscalerName(temporal);
    if (smoothing && nightcap::darwin::metal_offered()) {
        if (smaa) {
            nightcap::darwin::set_metal_scene_smaa();
        } else {
            nightcap::darwin::set_metal_scene_anti_aliasing(temporal);
        }
        std::fprintf(stderr, "[upscale] %s anti-aliases the 3D world under Metal\n", smoother);
    } else {
        if (smoothing) {
            std::fprintf(stderr, "[upscale] %s needs Metal; the 3D world is not anti-aliased\n", smoother);
        }
        nightcap::darwin::set_metal_scene_upscaling(upscaling, kind, [] {
            nightcap::darwin::set_metal_render_scale(100);
            nightcap::darwin::appkit::refit_windows();
        });
    }
    if (upscaling) std::fprintf(stderr, "[upscale] %s upscales the 3D world under Metal\n", name);
    const bool bloom_changed = graphics.bloom < 100 || graphics.bloom_threshold > 0;
    if (bloom_changed && !nightcap::darwin::metal_offered()) {
        std::fputs("[bloom] bloom settings need Metal; bloom stays as the game sets it\n", stderr);
    } else if (bloom_changed) {
        nightcap::darwin::set_metal_bloom(graphics.bloom, graphics.bloom_threshold,
                                          bundle / "Contents/Resources/shaders/shaders_metal_osx.pack");
    }
}

}
