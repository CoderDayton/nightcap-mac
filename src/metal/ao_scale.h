// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_METAL_AO_SCALE_H_
#define NIGHTCAP_SRC_METAL_AO_SCALE_H_

#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace nightcap::air {
struct EntryPoint;
}

namespace nightcap::metal {

class Function;
struct StageBindings;

// AoBlurUpsampleCS writes one ambient occlusion pixel a thread and finds what
// it reads at its grid position times CB1's SSAOParams (bytes 32 to 47), each
// 1 / the size the client asked for. Defined with the render scale, in
// render_scale.cc.
struct AoSlots {
    std::uint32_t constants = 0;
    std::uint32_t output = 0;
};
inline constexpr std::size_t kSsaoParamsAt = 32;

std::optional<AoSlots> AoUpsampleSlots(const Function& kernel, const air::EntryPoint& entry);

// HBAODepthDownFS reads the depth at (gl_FragCoord * 2 + 0.5) / CB1's
// TextureSize.xy, the depth's size as asked, with TextureSize.zw its inverse.
// `output` is the depth texture it reads.
std::optional<AoSlots> AoDepthDownSlots(const Function& fragment, const air::EntryPoint& entry);
// Before a draw that reads a depth asked at `asked` and made at `made`.
void ScaleAoDepthSize(const StageBindings& fragment, std::uint32_t slot, VkExtent2D asked, VkExtent2D made);
// Before a dispatch whose output was asked at `asked` and made at `made`.
void ScaleAoSize(const StageBindings& kernel, std::uint32_t slot, VkExtent2D asked, VkExtent2D made);
// The threadgroups that cover `made` as `groups` covered `asked`.
std::array<std::uint32_t, 3> ScaledGroups(const std::array<std::uint32_t, 3>& groups,
                                          const std::array<std::uint32_t, 3>& threads_per_group, VkExtent2D asked,
                                          VkExtent2D made);

}

#endif
