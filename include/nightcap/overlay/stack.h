// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <span>

#include "nightcap/graphics/overlay_source.h"

namespace nightcap::overlay {

// Everything drawn over the game, bottom first. Each item keeps its own layer, and so its texture.
enum class Item : std::uint8_t { kLocation, kStats };
inline constexpr std::size_t kItemCount = 2;
static_assert(kItemCount <= graphics::kMaxOverlayLayers);

struct ItemLayer {
    Item item = Item::kLocation;
    graphics::OverlayLayer layer;  // no bitmap hides the item
};

// The one frame that every overlay draws into. It is the renderers' overlay source while anything is attached, so
// with every overlay off a frame costs one atomic read.
class Stack final : public graphics::OverlaySource, public std::enable_shared_from_this<Stack> {
public:
    static std::shared_ptr<Stack> Create();

    class Attachment {
    public:
        ~Attachment();
        Attachment(const Attachment&) = delete;
        Attachment& operator=(const Attachment&) = delete;

    private:
        friend class Stack;
        Attachment(std::shared_ptr<Stack> stack, std::uint64_t id) : stack_(std::move(stack)), id_(id) {}

        std::shared_ptr<Stack> stack_;
        std::uint64_t id_;
    };

    // `view_changed` runs on the rendering thread with the stack locked: it must not attach, detach or show.
    std::unique_ptr<Attachment> Attach(std::function<void()> view_changed);

    // Items not named stay as they are.
    void Show(std::span<const ItemLayer> layers);

    void NoteView(std::uint32_t pixel_width, std::uint32_t pixel_height, float scale) override;
    std::shared_ptr<const graphics::OverlayFrame> Frame() const override { return frame_.load(); }

    // Frames since the first overlay attached.
    std::uint64_t presented() const { return presented_.load(std::memory_order_relaxed); }
    // Zero until the first of those frames.
    std::uint32_t width() const { return static_cast<std::uint32_t>(view_.load(std::memory_order_relaxed) >> 32); }
    std::uint32_t height() const { return static_cast<std::uint32_t>(view_.load(std::memory_order_relaxed)); }
    float scale() const;

private:
    Stack() = default;
    void Detach(std::uint64_t id);

    std::atomic<std::uint64_t> presented_{0};
    std::atomic<std::uint64_t> view_{0};
    std::atomic<std::uint32_t> scale_{0};
    std::atomic<std::shared_ptr<const graphics::OverlayFrame>> frame_;

    std::mutex lock_;
    std::array<graphics::OverlayLayer, kItemCount> items_{};
    std::map<std::uint64_t, std::function<void()>> attached_;
    std::uint64_t last_id_ = 0;
};

}
