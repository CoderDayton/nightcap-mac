// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/overlay/editor.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

#include "nightcap/overlay/grid.h"

namespace nightcap::overlay {
namespace {

constexpr std::uint32_t kEscape = 41;
constexpr std::uint32_t kF1 = 58;
constexpr std::uint32_t kF12 = 69;
constexpr float kSnap = 10.0F;
constexpr float kMargin = 24.0F;

std::atomic<std::shared_ptr<Editor>>& Slot() {
    static auto* slot = new std::atomic<std::shared_ptr<Editor>>();
    return *slot;
}

struct Snapped {
    std::int32_t at = 0;
    bool middle = false;
};

Snapped Snap(std::int32_t at, std::uint32_t size, std::uint32_t view, float scale, bool grid) {
    const auto pixels = [&](float points) { return static_cast<std::int32_t>(std::lround(points * scale)); };
    const std::int32_t room = std::max(0, static_cast<std::int32_t>(view) - static_cast<std::int32_t>(size));
    if (grid) {
        const std::int32_t to = SnapToGrid(at, size, view, scale);
        return {to, std::abs(to - room / 2) <= 1};
    }
    const std::int32_t reach = pixels(kSnap), margin = std::min(pixels(kMargin), room / 2);
    if (std::abs(at - room / 2) <= reach) return {room / 2, true};
    if (std::abs(at - margin) <= reach) return {margin, false};
    if (std::abs(at - (room - margin)) <= reach) return {room - margin, false};
    return {std::clamp(at, 0, room), false};
}

}

void SetEditor(std::shared_ptr<Editor> editor) { Slot().store(std::move(editor)); }

std::shared_ptr<Editor> CurrentEditor() { return Slot().load(); }

void Editor::Open(float scale) {
    bar_look_ = {
        scale > 0.0F ? scale : 1.0F, BarButton::kNone, !stack_->HasAttachments(), key_.load(std::memory_order_relaxed)};
    attachment_ = stack_->Attach([] {});
    bar_ = paint_(bar_look_);
    look_ = {};
    shift_ = false;
    pressed_ = BarButton::kNone;
    Publish();
}

void Editor::Close() {
    if (!open()) return;
    EndDrag();
    stack_->Edit(std::nullopt);
    attachment_.reset();
}

void Editor::Publish() {
    look_.bar = bar_.bitmap;
    look_.close = bar_.close;
    stack_->Edit(look_);
}

void Editor::HoldShift(bool held) {
    if (std::exchange(shift_, held) != held && drag_) DragTo(drag_->x, drag_->y);
}

bool Editor::OnKey(const KeyInput& key) {
    if (open()) HoldShift(key.shift);
    if (!key.pressed) {
        if (swallow_ != 0 && key.scancode == swallow_) {
            swallow_ = 0;
            return true;
        }
        return open();
    }
    if (key.repeat && swallow_ != 0 && key.scancode == swallow_) return true;
    const std::uint32_t wanted = key_.load(std::memory_order_relaxed);
    // Insert, Home and the like move the caret in a text box; the function keys do nothing there.
    const bool free = !key.typing || (key.scancode >= kF1 && key.scancode <= kF12);
    const bool toggles = wanted != 0 && key.scancode == wanted && !key.repeat && !key.modified && (free || open());
    if (toggles || (open() && key.scancode == kEscape && !key.repeat)) {
        swallow_ = key.scancode;
        open() ? Close() : Open(key.scale);
        return true;
    }
    return open();
}

BarButton Editor::ButtonAt(std::int32_t x, std::int32_t y) const {
    if (const std::optional<Rect> close = stack_->CloseRect(); close && close->Contains(x, y)) return BarButton::kClose;
    const std::optional<Rect> bar = stack_->BarRect();
    if (!bar) return BarButton::kNone;
    if (bar_.reset.Contains(x - bar->x, y - bar->y)) return BarButton::kReset;
    if (bar_.done.Contains(x - bar->x, y - bar->y)) return BarButton::kDone;
    return BarButton::kNone;
}

std::optional<Item> Editor::ItemAt(std::int32_t x, std::int32_t y) const {
    // Only the buttons block: an item dropped in the middle lies under the bar and must still come out.
    if (ButtonAt(x, y) != BarButton::kNone) return std::nullopt;
    for (std::size_t i = kItemCount; i-- > 0;) {
        const auto item = static_cast<Item>(i);
        if (const std::optional<Rect> at = stack_->Where(item); at && at->Contains(x, y)) return item;
    }
    return std::nullopt;
}

void Editor::DragTo(std::int32_t x, std::int32_t y) {
    const std::optional<Rect> at = stack_->Where(drag_->item);
    if (!at) {
        EndDrag();
        return;
    }
    drag_->x = x;
    drag_->y = y;
    const float scale = stack_->scale();
    const Snapped to_x = Snap(x - drag_->grab_x, at->width, stack_->width(), scale, shift_);
    const Snapped to_y = Snap(y - drag_->grab_y, at->height, stack_->height(), scale, shift_);
    stack_->Move(drag_->item, {to_x.at, to_y.at, at->width, at->height});
    if (look_.guide_x == to_x.middle && look_.guide_y == to_y.middle) return;
    look_.guide_x = to_x.middle;
    look_.guide_y = to_y.middle;
    Publish();
}

void Editor::EndDrag() {
    if (!drag_) return;
    drag_.reset();
    look_.guide_x = look_.guide_y = false;
    look_.held.reset();
    Publish();
    stack_->SaveSpots();
}

bool Editor::OnPointer(const PointerInput& pointer) {
    if (!open()) return false;
    if (!drag_) shift_ = pointer.shift;
    const auto x = static_cast<std::int32_t>(std::lround(pointer.x * static_cast<float>(stack_->width())));
    const auto y = static_cast<std::int32_t>(std::lround(pointer.y * static_cast<float>(stack_->height())));
    // The release can happen where this window never hears of it.
    if (drag_ && pointer.kind == PointerInput::Kind::kMove && !pointer.left) EndDrag();
    if (drag_ && pointer.kind == PointerInput::Kind::kMove) {
        shift_ = pointer.shift;
        DragTo(x, y);
        return true;
    }
    const BarButton button = ButtonAt(x, y);
    if (pointer.kind == PointerInput::Kind::kPress && pointer.left) {
        pressed_ = button;
        if (const std::optional<Item> item = ItemAt(x, y)) {
            const Rect at = *stack_->Where(*item);
            drag_ = Drag{*item, x - at.x, y - at.y, x, y};
            look_.held = *item;
            Publish();
        }
    } else if (pointer.kind == PointerInput::Kind::kRelease && pointer.left) {
        EndDrag();
        const BarButton clicked = std::exchange(pressed_, BarButton::kNone) == button ? button : BarButton::kNone;
        if (clicked == BarButton::kDone || clicked == BarButton::kClose) {
            Close();
            return true;
        }
        if (clicked == BarButton::kReset) stack_->ForgetSpots();
    }
    const std::optional<Item> hover = drag_ ? std::optional(drag_->item) : ItemAt(x, y);
    if (button == bar_look_.hot && hover == look_.hover) return true;
    if (button != bar_look_.hot) {
        bar_look_.hot = button;
        bar_ = paint_(bar_look_);
    }
    look_.hover = hover;
    Publish();
    return true;
}

}
