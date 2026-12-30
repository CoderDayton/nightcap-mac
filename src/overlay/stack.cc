// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/overlay/stack.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <utility>

namespace nightcap::overlay {
namespace {

constexpr float kDim = 0.45F;
constexpr float kOutline = 0.45F;
constexpr float kHotOutline = 1.0F;
constexpr float kGuide = 0.6F;
constexpr float kOutlineGap = 6.0F;

bool SameLayer(const graphics::OverlayLayer& a, const graphics::OverlayLayer& b) {
    return a.bitmap == b.bitmap && a.x == b.x && a.y == b.y && a.opacity == b.opacity;
}

// One pixel, stretched to whatever it fills.
std::shared_ptr<const graphics::OverlayBitmap> Pixel(std::uint8_t shade) {
    auto bitmap = std::make_shared<graphics::OverlayBitmap>();
    bitmap->id = 1;
    bitmap->width = bitmap->height = 1;
    bitmap->rgba = {shade, shade, shade, 255};
    return bitmap;
}

graphics::OverlayLayer Filled(const Rect& at, std::uint8_t shade, float opacity) {
    static const auto black = Pixel(0), white = Pixel(255);
    graphics::OverlayLayer layer{shade == 0 ? black : white, at.x, at.y, opacity};
    layer.width = at.width;
    layer.height = at.height;
    return layer;
}

std::int32_t Pixels(float points, float scale) {
    return std::max(1, static_cast<std::int32_t>(std::lround(points * scale)));
}

}

std::shared_ptr<Stack> Stack::Create(std::filesystem::path spots_file) {
    std::shared_ptr<Stack> stack(new Stack());
    stack->spots_file_ = std::move(spots_file);
    if (stack->spots_file_.empty()) return stack;
    if (Result<Spots> loaded = LoadSpots(stack->spots_file_)) {
        stack->spots_ = std::move(*loaded);
    } else {
        std::fprintf(stderr, "  [overlay] saved places ignored: %s\n", loaded.error().message.c_str());
    }
    stack->NoteMoved();
    return stack;
}

Stack::Attachment::~Attachment() { stack_->Detach(id_); }

std::unique_ptr<Stack::Attachment> Stack::Attach(std::function<void()> changed) {
    const std::lock_guard guard(lock_);
    if (attached_.empty()) {
        // Frames went uncounted while nothing was attached, so a count carried over would read as a low frame rate.
        presented_.store(0, std::memory_order_relaxed);
        view_.store(0, std::memory_order_relaxed);
        graphics::SetOverlaySource(shared_from_this());
    }
    const std::uint64_t id = ++last_id_;
    attached_.emplace(id, std::move(changed));
    return std::unique_ptr<Attachment>(new Attachment(shared_from_this(), id));
}

void Stack::Detach(std::uint64_t id) {
    const std::lock_guard guard(lock_);
    attached_.erase(id);
    if (attached_.empty() && graphics::CurrentOverlaySource().get() == this) graphics::SetOverlaySource(nullptr);
}

bool Stack::HasAttachments() const {
    const std::lock_guard guard(lock_);
    return !attached_.empty();
}

void Stack::Tell() const {
    for (const auto& [id, changed] : attached_) changed();
}

void Stack::Show(std::span<const ItemLayer> layers) {
    const std::lock_guard guard(lock_);
    bool changed = false;
    for (const ItemLayer& next : layers) {
        graphics::OverlayLayer& have = items_[static_cast<std::size_t>(next.item)];
        if (SameLayer(have, next.layer)) continue;
        have = next.layer;
        changed = true;
    }
    if (changed) Rebuild();
}

Rect Stack::Placed(std::size_t item) const {
    const graphics::OverlayLayer& layer = items_[item];
    const Size size{layer.bitmap->width, layer.bitmap->height};
    if (!spots_[item] || width() == 0 || height() == 0) return {layer.x, layer.y, size.width, size.height};
    return PlaceAt(*spots_[item], size, {width(), height()}, scale());
}

std::optional<Rect> Stack::Where(Item item) const {
    const std::lock_guard guard(lock_);
    const auto index = static_cast<std::size_t>(item);
    if (items_[index].bitmap == nullptr) return std::nullopt;
    return Placed(index);
}

std::optional<Rect> Stack::Bar() const {
    if (!edit_ || edit_->bar == nullptr) return std::nullopt;
    const std::uint32_t wide = edit_->bar->width, high = edit_->bar->height;
    return Rect{
        (static_cast<std::int32_t>(width()) - static_cast<std::int32_t>(wide)) / 2,
        (static_cast<std::int32_t>(height()) - static_cast<std::int32_t>(high)) / 2, wide, high};
}

std::optional<Rect> Stack::BarRect() const {
    const std::lock_guard guard(lock_);
    return Bar();
}

void Stack::AddOutline(graphics::OverlayFrame& frame, std::size_t item, const Rect& around) const {
    const std::int32_t gap = Pixels(kOutlineGap, scale()), line = Pixels(1.0F, scale());
    const std::int32_t left = around.x - gap, top = around.y - gap;
    const std::uint32_t wide = around.width + 2 * static_cast<std::uint32_t>(gap);
    const std::uint32_t high = around.height + 2 * static_cast<std::uint32_t>(gap);
    const auto thick = static_cast<std::uint32_t>(line);
    const float opacity = edit_->hot == static_cast<Item>(item) ? kHotOutline : kOutline;
    const std::array<Rect, 4> sides{{
        {left, top, wide, thick},
        {left, top + static_cast<std::int32_t>(high) - line, wide, thick},
        {left, top + line, thick, high - 2 * thick},
        {left + static_cast<std::int32_t>(wide) - line, top + line, thick, high - 2 * thick},
    }};
    for (std::size_t side = 0; side < sides.size(); ++side) {
        frame.layers[kFirstOutlineLayer + 4 * item + side] = Filled(sides[side], 255, opacity);
    }
}

void Stack::Rebuild() {
    const bool any =
        std::ranges::any_of(items_, [](const graphics::OverlayLayer& layer) { return layer.bitmap != nullptr; });
    const bool edits = edit_.has_value() && width() > 0 && height() > 0;
    if (!any && !edits) {
        frame_.store(nullptr);
        return;
    }
    auto frame = std::make_shared<graphics::OverlayFrame>();
    frame->count = edits ? kBarLayer + 1 : kFirstOutlineLayer;
    for (std::size_t i = 0; i < kItemCount; ++i) {
        if (items_[i].bitmap == nullptr) continue;
        const Rect at = Placed(i);
        graphics::OverlayLayer& layer = frame->layers[kFirstItemLayer + i] = items_[i];
        layer.x = at.x;
        layer.y = at.y;
        if (edits) AddOutline(*frame, i, at);
    }
    if (edits) {
        const std::int32_t line = Pixels(1.0F, scale());
        const auto thick = static_cast<std::uint32_t>(line);
        frame->layers[0] = Filled({0, 0, width(), height()}, 0, kDim);
        if (edit_->guide_x) {
            const std::int32_t middle = (static_cast<std::int32_t>(width()) - line) / 2;
            frame->layers[kFirstGuideLayer] = Filled({middle, 0, thick, height()}, 255, kGuide);
        }
        if (edit_->guide_y) {
            const std::int32_t middle = (static_cast<std::int32_t>(height()) - line) / 2;
            frame->layers[kFirstGuideLayer + 1] = Filled({0, middle, width(), thick}, 255, kGuide);
        }
        if (const std::optional<Rect> bar = Bar()) frame->layers[kBarLayer] = {edit_->bar, bar->x, bar->y, 1.0F};
    }
    frame_.store(std::move(frame));
}

void Stack::NoteMoved() {
    std::uint32_t moved = 0;
    for (std::size_t i = 0; i < kItemCount; ++i) moved |= (spots_[i] ? 1U : 0U) << i;
    if (moved_.exchange(moved, std::memory_order_relaxed) != moved) Tell();
}

void Stack::SetBase(Item item, const std::string& base) {
    const std::lock_guard guard(lock_);
    const auto index = static_cast<std::size_t>(item);
    bases_[index] = base;
    if (!spots_[index] || spots_[index]->base == base) return;
    spots_[index].reset();
    NoteMoved();
    Rebuild();
    Save();
}

void Stack::Move(Item item, const Rect& to) {
    const std::lock_guard guard(lock_);
    if (width() == 0 || height() == 0) return;
    const auto index = static_cast<std::size_t>(item);
    Spot spot = SpotOf(to, {width(), height()}, scale());
    spot.base = bases_[index];
    if (spots_[index] == spot) return;
    spots_[index] = std::move(spot);
    NoteMoved();
    Rebuild();
}

void Stack::ForgetSpots() {
    const std::lock_guard guard(lock_);
    spots_ = {};
    NoteMoved();
    Rebuild();
    Save();
}

void Stack::SaveSpots() {
    const std::lock_guard guard(lock_);
    Save();
}

void Stack::FinishSaving() {
    const std::lock_guard guard(lock_);
    if (saving_.valid()) saving_.wait();
}

void Stack::Save() {
    if (spots_file_.empty()) return;
    // One write at a time, so the newest is the one left on disk.
    if (saving_.valid()) saving_.wait();
    saving_ = std::async(std::launch::async, [file = spots_file_, spots = spots_] {
        if (const Result<void> saved = overlay::SaveSpots(file, spots); !saved) {
            std::fprintf(stderr, "  [overlay] places not saved: %s\n", saved.error().message.c_str());
        }
    });
}

void Stack::Edit(std::optional<EditLook> look) {
    const std::lock_guard guard(lock_);
    const bool toggled = look.has_value() != edit_.has_value();
    edit_ = std::move(look);
    editing_.store(edit_.has_value(), std::memory_order_relaxed);
    Rebuild();
    if (toggled) Tell();
}

void Stack::NoteView(std::uint32_t pixel_width, std::uint32_t pixel_height, float scale) {
    presented_.fetch_add(1, std::memory_order_relaxed);
    const std::uint64_t packed = (std::uint64_t{pixel_width} << 32) | pixel_height;
    const auto scale_bits = std::bit_cast<std::uint32_t>(scale > 0.0F ? scale : 1.0F);
    const bool resized = view_.exchange(packed, std::memory_order_relaxed) != packed;
    const bool rescaled = scale_.exchange(scale_bits, std::memory_order_relaxed) != scale_bits;
    if (!resized && !rescaled) return;
    const std::lock_guard guard(lock_);
    Rebuild();
    Tell();
}

float Stack::scale() const {
    const std::uint32_t bits = scale_.load(std::memory_order_relaxed);
    return bits == 0 ? 1.0F : std::bit_cast<float>(bits);
}

}
