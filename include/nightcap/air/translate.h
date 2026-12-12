// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_AIR_TRANSLATE_H_
#define NIGHTCAP_AIR_TRANSLATE_H_

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "nightcap/air/reflection.h"
#include "nightcap/base/result.h"

namespace nightcap::air {

// One descriptor set per kind of Metal slot, with the fragment stage's
// slots after the vertex stage's. Buffers are storage buffers.
enum class SlotKind : std::uint32_t { kBuffer, kTexture, kSampler };
constexpr std::uint32_t DescriptorSet(SlotKind kind) { return static_cast<std::uint32_t>(kind); }
constexpr std::uint32_t DescriptorBinding(Stage stage, SlotKind kind, std::uint32_t slot) {
    // Metal's slot counts on macOS: 31 buffers, 128 textures, 16 samplers.
    constexpr std::uint32_t kFragmentBase[] = {32, 128, 16};
    return slot + (stage == Stage::kFragment ? kFragmentBase[static_cast<std::uint32_t>(kind)] : 0);
}

inline constexpr std::uint32_t kThreadgroupSizeSpecIds[3] = {0, 1, 2};

// Each buffer is bound whole; the offset Metal binds it at is a 32-bit push
// constant, one per buffer argument in argument order, at this byte offset.
inline constexpr std::uint32_t kMostBuffersPerStage = 16;
constexpr std::uint32_t BufferOffsetPushConstant(Stage stage, std::uint32_t ordinal) {
    return 4 * (ordinal + (stage == Stage::kFragment ? kMostBuffersPerStage : 0));
}
// Position-reading fragment shaders see render scale undone: position * float2 (asked / made); textures
// flagged in the mask read whole texels at coordinates * float2 (made / asked), sizes / it, each side
// apart since each is rounded on its own. Takes the last five fragment offsets: Vulkan promises only 128
// bytes of push constants.
inline constexpr std::uint32_t kMostBuffersWithPosition = kMostBuffersPerStage - 5;
inline constexpr std::uint32_t kMostScaledTextureSlots = 32;
inline constexpr std::uint32_t kScaledTexturesPushConstant =
    BufferOffsetPushConstant(Stage::kFragment, kMostBuffersWithPosition);
inline constexpr std::uint32_t kTextureScalePushConstant = kScaledTexturesPushConstant + 4;
inline constexpr std::uint32_t kPositionScalePushConstant = kScaledTexturesPushConstant + 12;

struct Shader {
    EntryPoint entry;
    // SPIR-V 1.6 for Vulkan 1.3, its entry point named "main".
    std::vector<std::uint32_t> spirv;
};

// Translates the entry point `name` of an AIR module, as ReadMetallib gives
// it. Clip space is left as Metal's: draw with a viewport of negative
// height.
Result<Shader> Translate(std::span<const std::byte> bitcode, std::string_view name);

}

#endif
