// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/overlay_source.h"

#include <algorithm>
#include <atomic>
#include <utility>

namespace nightcap::graphics {
namespace {

std::atomic<std::shared_ptr<OverlaySource>>& Slot() {
    static auto* slot = new std::atomic<std::shared_ptr<OverlaySource>>();
    return *slot;
}

std::atomic<bool> g_has_source{false};

constexpr std::uint32_t kExtentStep = 64;

std::uint32_t RoundUp(std::uint32_t value) {
    const std::uint32_t at_least = std::max(value, kExtentStep);
    return (at_least + kExtentStep - 1) / kExtentStep * kExtentStep;
}

}

void SetOverlaySource(std::shared_ptr<OverlaySource> source) {
    const bool has = source != nullptr;
    Slot().store(std::move(source));
    g_has_source.store(has, std::memory_order_release);
}

std::shared_ptr<OverlaySource> CurrentOverlaySource() {
    if (!g_has_source.load(std::memory_order_acquire)) return nullptr;
    return Slot().load();
}

bool HasOverlaySource() { return g_has_source.load(std::memory_order_relaxed); }

bool UsableBitmap(const OverlayBitmap* bitmap) {
    return bitmap != nullptr && bitmap->width > 0 && bitmap->height > 0 &&
           bitmap->rgba.size() >= std::size_t{bitmap->width} * bitmap->height * 4;
}

LayerAction PlanLayer(const LayerTexture& have, const OverlayBitmap& next, std::uint32_t format) {
    if (have.format != format || have.width < next.width || have.height < next.height) return LayerAction::kRecreate;
    return next.id != 0 && have.id == next.id ? LayerAction::kKeep : LayerAction::kUpload;
}

LayerExtent GrownExtent(std::uint32_t width, std::uint32_t height) { return {RoundUp(width), RoundUp(height)}; }

std::optional<LayerClip> ClipLayer(const OverlayLayer& layer, std::uint32_t view_width, std::uint32_t view_height) {
    if (!UsableBitmap(layer.bitmap.get()) || !(layer.opacity > 0.0F)) return std::nullopt;
    const std::uint32_t width = layer.width != 0 ? layer.width : layer.bitmap->width;
    const std::uint32_t height = layer.height != 0 ? layer.height : layer.bitmap->height;
    const std::int64_t left = std::max<std::int64_t>(layer.x, 0);
    const std::int64_t top = std::max<std::int64_t>(layer.y, 0);
    const std::int64_t right = std::min<std::int64_t>(std::int64_t{layer.x} + width, view_width);
    const std::int64_t bottom = std::min<std::int64_t>(std::int64_t{layer.y} + height, view_height);
    if (right <= left || bottom <= top) return std::nullopt;
    return LayerClip{
        static_cast<std::int32_t>(left), static_cast<std::int32_t>(top), static_cast<std::uint32_t>(right - left),
        static_cast<std::uint32_t>(bottom - top)};
}

}
