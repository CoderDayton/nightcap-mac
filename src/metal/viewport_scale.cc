// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "viewport_scale.h"

#include <atomic>
#include <cstdio>
#include <mutex>

#include "bindings.h"
#include "bloom_scale.h"
#include "nightcap/air/reflection.h"
#include "nightcap/metal/resources.h"

namespace nightcap::metal {
namespace {

constexpr std::string_view kGlobalsType = "CB0";
// Globals' size on 0.748, the oldest client; it grows (0.750: 992).
constexpr std::uint32_t kGlobalsSize = 976;

std::mutex g_lock;
BloomMemo g_memo;

}

std::optional<std::uint32_t> GlobalsSlot(const air::EntryPoint& entry) {
    for (const air::Argument& argument : entry.arguments) {
        if (argument.kind == air::Argument::Kind::kBuffer && argument.type_name == kGlobalsType &&
            argument.buffer_size >= kGlobalsSize && argument.index < kBufferSlots) {
            return argument.index;
        }
    }
    return std::nullopt;
}

const std::byte* ScaleViewportSize(const StageBindings& stage, std::uint32_t slot, VkExtent2D asked, VkExtent2D made) {
    if ((asked.width == made.width && asked.height == made.height) || made.width == 0 || made.height == 0) {
        return nullptr;
    }
    const StageBindings::BufferBinding& bound = stage.buffers[slot];
    if (bound.buffer == nullptr || bound.offset + kInvViewportAt + 2 * sizeof(float) > bound.buffer->length()) {
        return nullptr;
    }
    auto* const contents = static_cast<std::byte*>(bound.buffer->contents());
    if (contents == nullptr) {
        static std::atomic<bool> told{false};
        if (!told.exchange(true)) {
            std::fputs("[upscale] the client's Globals are in GPU-only memory; shadows may draw offset below 100%\n",
                       stderr);
        }
        return nullptr;
    }
    std::byte* const block = contents + bound.offset;
    std::byte* const size = block + kInvViewportAt;
    const std::lock_guard guard(g_lock);
    ScaleOnce(g_memo, size, static_cast<float>(asked.width) / static_cast<float>(made.width));
    ScaleOnce(g_memo, size + sizeof(float), static_cast<float>(asked.height) / static_cast<float>(made.height));
    // As the client's didModifyRange: would; a managed buffer's GPU twin sees nothing else.
    bound.buffer->Modified(bound.offset + kInvViewportAt, 2 * sizeof(float));
    return block;
}

}
