// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>

#include "nightcap/graphics/overlay_source.h"
#include "nightcap/overlay/border.h"
#include "nightcap/overlay/spot.h"

namespace nightcap::overlay {

// Each thing drawn keeps its own layer, and so its texture: the dimmed game, a solid backing per item, the
// items, a border per item, two guide lines, the edit bar and the X that closes it.
inline constexpr std::size_t kFirstSolidLayer = 1;
inline constexpr std::size_t kFirstItemLayer = kFirstSolidLayer + kItemCount;
inline constexpr std::size_t kFirstBorderLayer = kFirstItemLayer + kItemCount;
inline constexpr std::size_t kFirstGuideLayer = kFirstBorderLayer + kItemCount;
inline constexpr std::size_t kBarLayer = kFirstGuideLayer + 2;
inline constexpr std::size_t kCloseLayer = kBarLayer + 1;
static_assert(kCloseLayer < graphics::kMaxOverlayLayers);

constexpr std::size_t LayerOf(Item item) { return kFirstItemLayer + static_cast<std::size_t>(item); }

struct ItemLayer {
    Item item = Item::kLocation;
    graphics::OverlayLayer layer;  // no bitmap hides the item
    float radius = 0.0F;           // of its corners, in pixels, for the border
    // The item's own shape, opaque. It fades in behind the item in edit mode, so nothing shows through.
    std::shared_ptr<const graphics::OverlayBitmap> solid = nullptr;
};

struct EditLook {
    std::optional<Item> hover;
    std::optional<Item> held;
    bool guide_x = false;
    bool guide_y = false;
    std::shared_ptr<const graphics::OverlayBitmap> bar;
    std::shared_ptr<const graphics::OverlayBitmap> close;
};

// The one frame that every overlay draws into. It is the renderers' overlay source while anything is attached, so
// with every overlay off a frame costs one atomic read.
class Stack final : public graphics::OverlaySource, public std::enable_shared_from_this<Stack> {
public:
    // Spots are read from `spots_file` and saved there; without one they last as long as the stack.
    static std::shared_ptr<Stack> Create(std::filesystem::path spots_file = {});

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

    // `changed` runs with the stack locked, on the rendering or input thread: call only the atomic readers below
    // from it, or it deadlocks.
    std::unique_ptr<Attachment> Attach(std::function<void()> changed);
    bool HasAttachments() const;

    void Show(std::span<const ItemLayer> layers);
    std::optional<Rect> Where(Item item) const;

    // The position setting an item starts from. A spot dragged from another one is dropped.
    void SetBase(Item item, const std::string& base);
    void Move(Item item, const Rect& to);
    void ForgetSpots();
    // Writes on another thread: the input thread also renders, and the write waits for the disk.
    void SaveSpots();
    void FinishSaving();

    void Edit(std::optional<EditLook> look);
    std::optional<Rect> BarRect() const;
    std::optional<Rect> CloseRect() const;

    void NoteView(std::uint32_t pixel_width, std::uint32_t pixel_height, float scale) override;
    std::shared_ptr<const graphics::OverlayFrame> Frame() const override { return frame_.load(); }

    bool editing() const { return editing_.load(std::memory_order_relaxed); }
    bool moved(Item item) const {
        return ((moved_.load(std::memory_order_relaxed) >> static_cast<unsigned>(item)) & 1U) != 0;
    }
    // Frames since the first overlay attached.
    std::uint64_t presented() const { return presented_.load(std::memory_order_relaxed); }
    // Zero until the first of those frames.
    std::uint32_t width() const { return static_cast<std::uint32_t>(view_.load(std::memory_order_relaxed) >> 32); }
    std::uint32_t height() const { return static_cast<std::uint32_t>(view_.load(std::memory_order_relaxed)); }
    float scale() const;

private:
    Stack() = default;
    void Detach(std::uint64_t id);
    // The rest need `lock_`.
    void Rebuild();
    void Animate();
    Rect Placed(std::size_t item) const;
    std::optional<Rect> Bar() const;
    std::optional<Rect> CloseButton() const;
    void NoteMoved();
    void Save();
    void Tell() const;

    std::atomic<std::uint64_t> presented_{0};
    std::atomic<std::uint64_t> view_{0};
    std::atomic<std::uint32_t> scale_{0};
    std::atomic<bool> editing_{false};
    std::atomic<bool> animating_{false};
    std::atomic<std::uint32_t> moved_{0};
    std::atomic<std::shared_ptr<const graphics::OverlayFrame>> frame_;

    mutable std::mutex lock_;
    std::array<graphics::OverlayLayer, kItemCount> items_{};
    std::array<float, kItemCount> radii_{};
    std::array<std::shared_ptr<const graphics::OverlayBitmap>, kItemCount> solids_{};
    float solid_ = 0.0F;  // 0 to 1
    std::array<Border, kItemCount> borders_{};
    std::chrono::steady_clock::time_point stepped_at_;
    std::array<std::string, kItemCount> bases_{};
    Spots spots_{};
    std::filesystem::path spots_file_;
    std::future<void> saving_;
    std::optional<EditLook> edit_;
    std::map<std::uint64_t, std::function<void()>> attached_;
    std::uint64_t last_id_ = 0;
};

}
