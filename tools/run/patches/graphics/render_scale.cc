// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Render scale: draws the 3D world at a lower resolution for more frames while menus stay
// sharp. The upscalers bring it back to full size.

#include <atomic>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

#include "patches/patches.h"

namespace nightcap::run {
namespace {

// The renderer's scale lookup (0.747 and 0.748): DebugDynamicRenderKiloPixels
// when set, else automatic DRS, else 1. The 3D view is drawn at that share of
// the window's width and height and upscaled before the GUI is drawn.
constexpr std::int16_t kScaleLookup[] = {0x55, 0x48, 0x89, 0xe5, 0x8b, 0x05, X,    X,    X,    X,    0x85, 0xc0,
                                         0x7e, X,    0x8b, 0x4f, 0x1c, 0x0f, 0xaf, 0x4f, 0x18, 0xf3, 0x0f, 0x2a,
                                         0xc1, 0xf3, 0x0f, 0x5e, 0x05, X,    X,    X,    X,    0xf3, 0x0f, 0x2a,
                                         0xc8, 0xf3, 0x0f, 0x5e, 0xc8, 0xf3, 0x0f, 0x51, 0xc9};

// Read by the client every frame, and set back to 1 from the Metal layer.
std::atomic<float> g_scale{1.0F};

float render_scale(const void*) { return g_scale.load(std::memory_order_relaxed); }

}  // namespace

unsigned char* locate_render_scale(std::span<unsigned char> text) {
    const std::optional<std::size_t> match = find_unique(text, kScaleLookup);
    return match ? text.data() + *match : nullptr;
}

void restore_full_render_scale() { g_scale.store(1.0F, std::memory_order_relaxed); }

bool install_render_scale(std::uintptr_t header_address, int percent) {
    if (percent >= 100) return false;
    PatchLog log("render scale");
    unsigned char* const lookup = locate_render_scale(text_section(header_address));
    log.searched();
    if (lookup == nullptr) {
        log.skipped("the 3D world is drawn at the window's size");
        return false;
    }
    g_scale.store(static_cast<float>(percent) / 100.0F, std::memory_order_relaxed);
    log.jump(lookup, reinterpret_cast<const void*>(&render_scale),
             ": the 3D world at " + std::to_string(percent) + "%");
    return true;
}

}
