// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_OVERLAY_SOURCE_H_
#define NIGHTCAP_GRAPHICS_OVERLAY_SOURCE_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace nightcap::graphics {

inline constexpr std::size_t kMaxOverlayLayers = 16;

struct OverlayBitmap {
    std::uint64_t id = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgba;
};

struct OverlayLayer {
    std::shared_ptr<const OverlayBitmap> bitmap;
    std::int32_t x = 0;
    std::int32_t y = 0;
    float opacity = 1.0F;
    // Drawn larger than the bitmap, its last column and row fill the rest. 0 is the bitmap's own size.
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct OverlayFrame {
    std::array<OverlayLayer, kMaxOverlayLayers> layers{};
    std::size_t count = 0;
};

class OverlaySource {
public:
    virtual ~OverlaySource() = default;
    virtual void NoteView(std::uint32_t pixel_width, std::uint32_t pixel_height, float scale) = 0;
    virtual std::shared_ptr<const OverlayFrame> Frame() const = 0;
};

void SetOverlaySource(std::shared_ptr<OverlaySource> source);
std::shared_ptr<OverlaySource> CurrentOverlaySource();
bool HasOverlaySource();

enum class LayerAction { kKeep, kUpload, kRecreate };

struct LayerTexture {
    std::uint64_t id = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t format = 0;
};

struct LayerExtent {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct LayerClip {
    std::int32_t left = 0;
    std::int32_t top = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

bool UsableBitmap(const OverlayBitmap* bitmap);
LayerAction PlanLayer(const LayerTexture& have, const OverlayBitmap& next, std::uint32_t format);
LayerExtent GrownExtent(std::uint32_t width, std::uint32_t height);
std::optional<LayerClip> ClipLayer(const OverlayLayer& layer, std::uint32_t view_width, std::uint32_t view_height);

}

#endif
