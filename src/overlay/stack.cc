// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/overlay/stack.h"

#include <algorithm>
#include <bit>
#include <utility>

namespace nightcap::overlay {
namespace {

bool SameLayer(const graphics::OverlayLayer& a, const graphics::OverlayLayer& b) {
    return a.bitmap == b.bitmap && a.x == b.x && a.y == b.y && a.opacity == b.opacity;
}

}

std::shared_ptr<Stack> Stack::Create() { return std::shared_ptr<Stack>(new Stack()); }

Stack::Attachment::~Attachment() { stack_->Detach(id_); }

std::unique_ptr<Stack::Attachment> Stack::Attach(std::function<void()> view_changed) {
    const std::lock_guard guard(lock_);
    if (attached_.empty()) {
        // Frames went uncounted while nothing was attached, so a count carried over would read as a low frame rate.
        presented_.store(0, std::memory_order_relaxed);
        view_.store(0, std::memory_order_relaxed);
        graphics::SetOverlaySource(shared_from_this());
    }
    const std::uint64_t id = ++last_id_;
    attached_.emplace(id, std::move(view_changed));
    return std::unique_ptr<Attachment>(new Attachment(shared_from_this(), id));
}

void Stack::Detach(std::uint64_t id) {
    const std::lock_guard guard(lock_);
    attached_.erase(id);
    if (attached_.empty() && graphics::CurrentOverlaySource().get() == this) graphics::SetOverlaySource(nullptr);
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
    if (!changed) return;
    std::shared_ptr<graphics::OverlayFrame> frame;
    if (std::ranges::any_of(items_, [](const graphics::OverlayLayer& layer) { return layer.bitmap != nullptr; })) {
        frame = std::make_shared<graphics::OverlayFrame>();
        std::ranges::copy(items_, frame->layers.begin());
        frame->count = kItemCount;
    }
    frame_.store(std::move(frame));
}

void Stack::NoteView(std::uint32_t pixel_width, std::uint32_t pixel_height, float scale) {
    presented_.fetch_add(1, std::memory_order_relaxed);
    const std::uint64_t packed = (std::uint64_t{pixel_width} << 32) | pixel_height;
    const auto scale_bits = std::bit_cast<std::uint32_t>(scale);
    const bool resized = view_.exchange(packed, std::memory_order_relaxed) != packed;
    const bool rescaled = scale_.exchange(scale_bits, std::memory_order_relaxed) != scale_bits;
    if (!resized && !rescaled) return;
    const std::lock_guard guard(lock_);
    for (const auto& [id, view_changed] : attached_) view_changed();
}

float Stack::scale() const { return std::bit_cast<float>(scale_.load(std::memory_order_relaxed)); }

}
