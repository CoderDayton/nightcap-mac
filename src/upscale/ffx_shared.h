// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_UPSCALE_FFX_SHARED_H_
#define NIGHTCAP_SRC_UPSCALE_FFX_SHARED_H_

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cfloat>
#include <cstdint>

// What FSR 3.1's upscaler and its frame generation both hand FidelityFX.
namespace nightcap::upscale::ffx {

// The client's near plane, as SGSR 2 takes it too.
constexpr float kNear = 0.1F;

// Only valid for depth.comp's conventional depth: infinite far plane, 0 near.
inline std::array<float, 4> DeviceToViewDepth(float tan_half_x, VkExtent2D render) {
    const float aspect = static_cast<float>(render.width) / static_cast<float>(render.height);
    return {1.0F + FLT_EPSILON, -kNear - FLT_EPSILON, tan_half_x, tan_half_x / aspect};
}

// ffxSpdSetup over a whole image: its 64x64 tiles and the mips it writes.
struct Spd {
    std::uint32_t groups_x = 0;
    std::uint32_t groups_y = 0;
    std::uint32_t mips = 0;
};

inline Spd SpdSetup(VkExtent2D size) {
    return {
        (size.width - 1) / 64 + 1, (size.height - 1) / 64 + 1,
        std::min(static_cast<std::uint32_t>(std::bit_width(std::max(size.width, size.height))) - 1, 12U)};
}

}  // namespace nightcap::upscale::ffx

#endif
