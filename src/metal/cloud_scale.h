// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_METAL_CLOUD_SCALE_H_
#define NIGHTCAP_SRC_METAL_CLOUD_SCALE_H_

#include <vulkan/vulkan.h>

#include <cstdint>
#include <optional>

namespace nightcap::air {
struct EntryPoint;
}

namespace nightcap::metal {

class Function;
struct StageBindings;

// The clouds' raymarch shaders turn gl_FragCoord into a position with CB4[0].xy,
// 2 / the size the client asked for (0.748: CloudsDist* half, CloudsWind* quarter).
// Defined with the render scale, in render_scale.cc.
std::optional<std::uint32_t> CloudSizeSlot(const Function& fragment, const air::EntryPoint& entry);
// Before a draw into a pass of `asked` made at `made`.
void ScaleCloudSize(const StageBindings& fragment, std::uint32_t slot, VkExtent2D asked, VkExtent2D made);

}

#endif
