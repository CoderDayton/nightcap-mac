// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/overlay/editor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "nightcap/overlay/snap.h"

namespace nightcap::overlay {
namespace {

constexpr std::uint32_t kEscape = 41;
constexpr std::uint32_t kF1 = 58;
constexpr std::uint32_t kF12 = 69;
constexpr float kGripReach = 8.0F;
constexpr float kCardReach = 12.0F;
constexpr float kNotch = 0.05F;
constexpr std::array kCorners = {Corner::kTopLeft, Corner::kTopRight, Corner::kBottomLeft, Corner::kBottomRight};

std::atomic<std::shared_ptr<Editor>>& Slot() {
    static auto* slot = new std::atomic<std::shared_ptr<Editor>>();
    return *slot;
}

bool Within(const std::optional<Rect>& at, std::int32_t x, std::int32_t y, std::int32_t reach = 0) {
    if (!at) return false;
    const auto more = static_cast<std::uint32_t>(2 * reach);
    return Rect{at->x - reach, at->y - reach, at->width + more, at->height + more}.Contains(x, y);
}

bool Overlap(std::int32_t a, std::uint32_t a_size, std::int32_t b, std::uint32_t b_size) {
    return a < b + static_cast<std::int32_t>(b_size) && b < a + static_cast<std::int32_t>(a_size);
}

}

void SetEditor(std::shared_ptr<Editor> editor) { Slot().store(std::move(editor)); }

std::shared_ptr<Editor> CurrentEditor() { return Slot().load(); }

void Editor::Open(float scale) {
    const std::uint32_t key = key_.load(std::memory_order_relaxed);
    toolbar_look_ = {scale, !stack_->HasAttachments(), name_key_ ? name_key_(key) : std::string()};
    card_look_ = {};
    attachment_ = stack_->Attach([] {});
    look_ = {};
    hot_ = pressed_ = Button::kNone;
    shift_ = unsaved_ = pulls_ = false;
    scroll_ = 0.0F;
    Resize(scale);
}

void Editor::Resize(float scale) {
    toolbar_look_.scale = card_look_.scale = scale;
    card_ = {};
    grip_ = panels_.PaintGrip(scale);
    for (std::size_t i = 1; i < kButtonCount; ++i) glows_[i] = panels_.PaintGlow(static_cast<Button>(i), scale);
    look_.grip = nullptr;
    pulls_ = false;
    toolbar_ = panels_.PaintToolbar(toolbar_look_);
    look_.toolbar = toolbar_.bitmap;
    PaintCard();
    Publish();
}

void Editor::Close() {
    if (!open()) return;
    Finish();
    if (unsaved_) stack_->SaveChanges();
    stack_->Edit(std::nullopt);
    attachment_.reset();
}

void Editor::Publish() {
    look_.glow = GlowNow();
    stack_->Edit(look_);
}

Glow Editor::GlowNow() const {
    const Button hot = slide_ ? slide_->slider : pulls_ ? Button::kGrip : drag_ ? Button::kNone : hot_;
    Glow glow{glows_[static_cast<std::size_t>(hot)]};
    if (glow.bitmap == nullptr) return {};
    const auto middle = [](const Rect& at) {
        return Point{
            static_cast<float>(at.x) + static_cast<float>(at.width) / 2.0F,
            static_cast<float>(at.y) + static_cast<float>(at.height) / 2.0F};
    };
    Point over;
    switch (hot) {
    case Button::kReset: over = middle(toolbar_.reset); break;
    case Button::kClose: over = toolbar_.cross; break;
    case Button::kEye: over = middle(card_.eye); break;
    case Button::kSize: over = card_.size_knob; break;
    case Button::kOpacity: over = card_.opacity_knob; break;
    default: break;
    }
    const bool bar = hot == Button::kReset || hot == Button::kClose;
    glow.on = hot == Button::kGrip ? Glow::On::kCorner : bar ? Glow::On::kToolbar : Glow::On::kCard;
    glow.x = static_cast<std::int32_t>(std::lround(over.x - static_cast<float>(glow.bitmap->width) / 2.0F));
    glow.y = static_cast<std::int32_t>(std::lround(over.y - static_cast<float>(glow.bitmap->height) / 2.0F));
    return glow;
}

void Editor::PaintCard() {
    if (!look_.hover || drag_) {
        look_.card = nullptr;
        return;
    }
    CardLook next{card_look_.scale, stack_->NameOf(*look_.hover), stack_->StyleOf(*look_.hover)};
    if (card_.bitmap == nullptr || next != card_look_) {
        card_look_ = std::move(next);
        card_ = panels_.PaintCard(card_look_);
    }
    look_.card = card_.bitmap;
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
        open() ? Close() : Open(PanelScale(key.scale > 0.0F ? key.scale : 1.0F, key.height));
        return true;
    }
    return open();
}

bool Editor::OnPointer(const PointerInput& pointer) {
    using Kind = PointerInput::Kind;
    if (!open()) return false;
    if (const float scale = stack_->panel_scale(); scale != toolbar_look_.scale && stack_->height() > 0 && !Busy()) {
        Resize(scale);
    }
    const Pixel at{
        static_cast<std::int32_t>(std::lround(pointer.x * static_cast<float>(stack_->width()))),
        static_cast<std::int32_t>(std::lround(pointer.y * static_cast<float>(stack_->height())))};
    if (pointer.kind == Kind::kMove) {
        // The release can happen where this window never hears of it.
        if (Busy() && !pointer.left) Finish();
        shift_ = pointer.shift;
        if (drag_) {
            DragTo(at);
        } else if (resize_) {
            ResizeTo(at);
        } else if (slide_) {
            SlideTo(at);
        } else {
            Hover(at);
        }
        return true;
    }
    if (pointer.kind == Kind::kScroll) {
        Scroll(at, pointer.scroll);
    } else if (pointer.left) {
        shift_ = pointer.shift;
        pointer.kind == Kind::kPress ? Press(at) : Release(at);
    }
    return true;
}

Button Editor::ButtonAt(Pixel at) const {
    if (const std::optional<Rect> bar = stack_->ToolbarRect()) {
        const std::int32_t x = at.x - bar->x, y = at.y - bar->y;
        if (toolbar_.reset.Contains(x, y)) return Button::kReset;
        if (toolbar_.close.Contains(x, y)) return Button::kClose;
    }
    if (const std::optional<Rect> card = stack_->CardRect()) {
        const std::int32_t x = at.x - card->x, y = at.y - card->y;
        if (card_.eye.Contains(x, y)) return Button::kEye;
        if (card_.size.Contains(x, y)) return Button::kSize;
        if (card_.opacity.Contains(x, y)) return Button::kOpacity;
    }
    return Button::kNone;
}

std::optional<Item> Editor::ItemAt(Pixel at) const {
    if (ButtonAt(at) != Button::kNone || Within(stack_->CardRect(), at.x, at.y)) return std::nullopt;
    for (std::size_t i = kItemCount; i-- > 0;) {
        const auto item = static_cast<Item>(i);
        if (Within(stack_->Where(item), at.x, at.y)) return item;
    }
    return std::nullopt;
}

std::optional<Item> Editor::FocusAt(Pixel at) const {
    const Button button = ButtonAt(at);
    if (button == Button::kReset || button == Button::kClose) return std::nullopt;
    const std::optional<Rect> card = stack_->CardRect();
    if (look_.hover && (Within(card, at.x, at.y) || GripAt(*look_.hover, at))) return look_.hover;
    if (const std::optional<Item> item = ItemAt(at)) return item;
    // The card stays while the pointer crosses the gap to it.
    const auto reach = static_cast<std::int32_t>(std::lround(kCardReach * stack_->panel_scale()));
    return Within(card, at.x, at.y, reach) ? look_.hover : std::nullopt;
}

Corner Editor::ClosestCorner(Item item, Pixel at) const {
    const auto away = [&](Corner corner) {
        const Point point = stack_->CornerOf(item, corner).value_or(Point{});
        return std::hypot(point.x - static_cast<float>(at.x), point.y - static_cast<float>(at.y));
    };
    return *std::ranges::min_element(kCorners, {}, away);
}

std::optional<Corner> Editor::GripAt(Item item, Pixel at) const {
    const Corner corner = ClosestCorner(item, at);
    const std::optional<Point> point = stack_->CornerOf(item, corner);
    if (!point) return std::nullopt;
    const float away = std::hypot(point->x - static_cast<float>(at.x), point->y - static_cast<float>(at.y));
    return away <= kGripReach * stack_->panel_scale() ? std::optional(corner) : std::nullopt;
}

void Editor::Hover(Pixel at) {
    const Button hot = ButtonAt(at);
    const std::optional<Item> focus = FocusAt(at);
    EditLook next = look_;
    next.hover = focus;
    next.grip = nullptr;
    bool pulls = false;
    if (focus && hot == Button::kNone) {
        pulls = GripAt(*focus, at).has_value();
        if (pulls || Within(stack_->Where(*focus), at.x, at.y)) {
            next.corner = ClosestCorner(*focus, at);
            next.grip = grip_;
        }
    }
    if (hot == hot_ && pulls == pulls_ && next.hover == look_.hover && next.grip == look_.grip &&
        next.corner == look_.corner)
        return;
    if (next.hover != look_.hover && unsaved_) {
        stack_->SaveChanges();
        unsaved_ = false;
    }
    look_ = std::move(next);
    hot_ = hot;
    pulls_ = pulls;
    PaintCard();
    Publish();
}

void Editor::Press(Pixel at) {
    Hover(at);
    pressed_ = hot_;
    const std::optional<Item> item = look_.hover;
    if (item && (pressed_ == Button::kSize || pressed_ == Button::kOpacity)) {
        slide_ = Slide{*item, pressed_, stack_->CardRect().value_or(Rect{})};
        look_.card_at = slide_->card;
        if (pressed_ == Button::kOpacity) look_.preview = item;
        SlideTo(at);
        Publish();
        return;
    }
    if (!item || pressed_ != Button::kNone) return;
    const std::optional<Rect> rect = stack_->Where(*item);
    if (!rect) return;
    if (const std::optional<Corner> corner = GripAt(*item, at)) {
        const Corner fixed = Opposite(*corner);
        const bool right = fixed == Corner::kTopRight || fixed == Corner::kBottomRight;
        const bool bottom = fixed == Corner::kBottomLeft || fixed == Corner::kBottomRight;
        resize_ = Pull{
            *item, stack_->StyleOf(*item).size,
            Pixel{
                rect->x + (right ? static_cast<std::int32_t>(rect->width) : 0),
                rect->y + (bottom ? static_cast<std::int32_t>(rect->height) : 0)},
            at};
        stack_->Hold(*item, fixed);
        look_.held = item;
    } else if (rect->Contains(at.x, at.y)) {
        drag_ = Drag{*item, {at.x - rect->x, at.y - rect->y}, at};
        look_.held = item;
        look_.grip = nullptr;
        PaintCard();
    }
    Publish();
}

void Editor::Release(Pixel at) {
    const Button pressed = std::exchange(pressed_, Button::kNone);
    if (Busy()) {
        Finish();
    } else if (pressed != Button::kNone && pressed == ButtonAt(at)) {
        if (pressed == Button::kClose) {
            Close();
            return;
        }
        if (pressed == Button::kReset) {
            stack_->Reset();
            unsaved_ = false;
        }
        if (pressed == Button::kEye && look_.hover) {
            Style style = stack_->StyleOf(*look_.hover);
            style.hidden = !style.hidden;
            ChangeStyle(*look_.hover, style);
        }
    }
    Hover(at);
}

void Editor::Scroll(Pixel at, float notches) {
    if (Busy()) return;
    Hover(at);
    if (!look_.hover) return;
    // Touchpads send parts of a notch.
    scroll_ += notches;
    const float whole = std::trunc(scroll_);
    scroll_ -= whole;
    if (whole == 0.0F) return;
    Style style = stack_->StyleOf(*look_.hover);
    style.size += whole * kNotch;
    ChangeStyle(*look_.hover, style);
}

void Editor::ChangeStyle(Item item, const Style& style) {
    stack_->SetStyle(item, style);
    unsaved_ = true;
    PaintCard();
    Publish();
}

void Editor::DragTo(Pixel at) {
    const std::optional<Rect> rect = stack_->Where(drag_->item);
    if (!rect) {
        Finish();
        return;
    }
    drag_->pointer = at;
    const std::int32_t x = at.x - drag_->grab.x, y = at.y - drag_->grab.y;
    std::vector<Neighbour> across, down;
    for (std::size_t i = 0; i < kItemCount; ++i) {
        const auto item = static_cast<Item>(i);
        if (item == drag_->item || stack_->hidden(item)) continue;
        const std::optional<Rect> other = stack_->Where(item);
        if (!other) continue;
        across.push_back({other->x, other->width, Overlap(y, rect->height, other->y, other->height)});
        down.push_back({other->y, other->height, Overlap(x, rect->width, other->x, other->width)});
    }
    const float scale = stack_->scale();
    const Snapped to_x = Snap(x, rect->width, stack_->width(), scale, shift_, across);
    const Snapped to_y = Snap(y, rect->height, stack_->height(), scale, shift_, down);
    stack_->Move(drag_->item, {to_x.at, to_y.at, rect->width, rect->height});
    if (look_.guide_x == to_x.guide && look_.guide_y == to_y.guide) return;
    look_.guide_x = to_x.guide;
    look_.guide_y = to_y.guide;
    Publish();
}

void Editor::ResizeTo(Pixel at) {
    const Pull& pull = *resize_;
    const auto from_x = static_cast<float>(pull.start.x - pull.fixed.x),
               from_y = static_cast<float>(pull.start.y - pull.fixed.y);
    const float length = from_x * from_x + from_y * from_y;
    if (length <= 0.0F) return;
    const float along =
        static_cast<float>(at.x - pull.fixed.x) * from_x + static_cast<float>(at.y - pull.fixed.y) * from_y;
    Style style = stack_->StyleOf(pull.item);
    style.size = pull.size * along / length;
    ChangeStyle(pull.item, style);
}

void Editor::SlideTo(Pixel at) {
    if (card_.track_length <= 0.0F) return;
    const float along =
        std::clamp((static_cast<float>(at.x - slide_->card.x) - card_.track) / card_.track_length, 0.0F, 1.0F);
    Style style = stack_->StyleOf(slide_->item);
    if (slide_->slider == Button::kSize) {
        style.size = SizeAt(along);
        if (std::abs(style.size - 1.0F) < 1.5F * kNotch) style.size = 1.0F;
    } else {
        style.opacity = along;
    }
    ChangeStyle(slide_->item, style);
}

void Editor::Finish() {
    if (!Busy()) return;
    if (resize_) {
        if (const std::optional<Rect> at = stack_->Where(resize_->item)) stack_->Move(resize_->item, *at);
    }
    drag_.reset();
    resize_.reset();
    slide_.reset();
    look_.held = look_.preview = std::nullopt;
    look_.guide_x = look_.guide_y = std::nullopt;
    look_.card_at.reset();
    PaintCard();
    Publish();
    stack_->SaveChanges();
    unsaved_ = false;
}

void Editor::HoldShift(bool held) {
    if (std::exchange(shift_, held) != held && drag_) DragTo(drag_->pointer);
}

}
