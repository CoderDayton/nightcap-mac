// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_METAL_VIEWPORT_SCALE_H_
#define NIGHTCAP_SRC_METAL_VIEWPORT_SCALE_H_

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <optional>

namespace nightcap::air {
struct EntryPoint;
}

namespace nightcap::metal {

struct StageBindings;

// The client's per-frame constants (Globals, CB0) hold invViewportWH, 1 / the
// size the client asked for, at byte 800. Surface, terrain, water, grass and
// soft-particle shaders read screen-sized images (ambient occlusion, depth) at
// gl_FragCoord * invViewportWH, so a pass made smaller needs 1 / the made size.
inline constexpr std::size_t kInvViewportAt = 800;

// The stage's buffer slot holding Globals, if it takes them.
std::optional<std::uint32_t> GlobalsSlot(const air::EntryPoint& entry);

// Before a draw into a pass of `asked` made at `made`. Returns the scaled
// block's address, null if nothing was scaled.
const std::byte* ScaleViewportSize(const StageBindings& stage, std::uint32_t slot, VkExtent2D asked, VkExtent2D made);

}

#endif
