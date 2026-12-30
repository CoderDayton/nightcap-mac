// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/mouse_grab.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace nightcap::window {
namespace {

WindowPoint Clamp(WindowPoint at, WindowSize size) {
    const float max_x = std::max(size.width - 1.0F, 0.0F);
    const float max_y = std::max(size.height - 1.0F, 0.0F);
    return WindowPoint{std::clamp(at.x, 0.0F, max_x), std::clamp(at.y, 0.0F, max_y)};
}

WindowPoint Centre(WindowSize size) { return Clamp(WindowPoint{size.width / 2.0F, size.height / 2.0F}, size); }

}

void GrabPolicy::ReportCursor(CursorShape shape, CursorImagePtr image, bool hidden) {
    if (shape == CursorShape::kCustom && image == nullptr) shape = CursorShape::kHidden;
    if (shape != CursorShape::kCustom) image.reset();
    picture_ = shape;
    picture_image_ = image;
    reported_ = hidden ? CursorShape::kHidden : shape;
    reported_image_ = hidden ? nullptr : std::move(image);
}

GrabPlan GrabPolicy::Plan(const GrabEvent& event, const GrabContext& context) {
    switch (event.cause) {
    case GrabCause::kTick:
    case GrabCause::kPointerEntered: lock_ = event.lock; return Decide(context);
    case GrabCause::kRecentre: {
        lock_ = event.lock;
        recentring_ = true;
        GrabPlan plan = Decide(context);
        recentring_ = false;
        return plan;
    }
    case GrabCause::kFocusGained:
        focused_ = true;
        lock_ = event.lock;
        return Decide(context);
    case GrabCause::kRightPress:
        focused_ = true;
        if (!right_held_ && !shown_.grabbed) press_at_ = event.at;
        right_held_ = true;
        return Decide(context);
    case GrabCause::kRightRelease:
        press_at_.reset();
        right_held_ = false;
        return Decide(context);
    case GrabCause::kFocusLost: focused_ = false; return Release(false, context);
    case GrabCause::kShutdown: focused_ = false; return Release(true, context);
    }
    return {};
}

GrabPlan GrabPolicy::Release(bool restore, const GrabContext& context) {
    right_held_ = false;
    pan_latched_ = false;
    press_at_.reset();
    unlocked_since_.reset();
    position_since_.reset();
    position_held_ = false;
    return Order(Target{}, restore, context);
}

GrabPlan GrabPolicy::Decide(const GrabContext& context) {
    if (!focused_) return Release(false, context);
    const bool answered = lock_.has_value();
    const MouseLock lock = lock_.value_or(MouseLock{});
    bool native = answered && lock.center;
    if (!native && answered && shown_.grabbed && shown_.centered) {
        if (!unlocked_since_) unlocked_since_ = Moment{context.frame, context.ms};
        native = context.frame - unlocked_since_->frame < kUnlockGraceFrames &&
                 context.ms - unlocked_since_->ms < kUnlockGraceMs;
    } else {
        unlocked_since_.reset();
    }

    const bool client_pans = !answered || lock.current_position;
    const bool dragging = right_held_ && context.in_game && (client_pans || pan_latched_);
    pan_latched_ = dragging && (pan_latched_ || (answered && lock.current_position));
    const bool holding = answered && lock.place_warps != seen_place_warps_;
    if (answered) seen_place_warps_ = lock.place_warps;
    if (!answered || !lock.current_position || lock.center || !context.in_game) {
        position_since_.reset();
        position_held_ = false;
    } else if (right_held_ && !position_held_) {
        position_since_.reset();
    } else if (holding && !position_held_) {
        if (!position_since_) position_since_ = Moment{context.frame, context.ms};
        position_held_ = context.frame - position_since_->frame >= kPositionLockFrames &&
                         context.ms - position_since_->ms >= kPositionLockMs;
    }
    const bool grab = native || dragging || position_held_;
    if (native && !dragging && !shown_.grabbed && !context.inside) {
        GrabPlan waiting;
        waiting.ms = context.ms;
        waiting.next = shown_;
        return waiting;
    }

    const CursorShape free_shape = answered ? reported_ : CursorShape::kArrow;
    const CursorImagePtr free_image = answered ? reported_image_ : nullptr;
    Target target;
    if (!grab) {
        target.cursor = free_shape;
        target.image = free_image;
        return Order(target, true, context);
    }
    target.relative = true;
    target.center = native;
    if (!shown_.grabbed) {
        grab_cursor_ = free_shape;
        grab_image_ = free_image;
        grab_picture_ = picture_;
        grab_picture_image_ = picture_image_;
    } else if (answered && picture_ != CursorShape::kHidden &&
               (picture_ != grab_picture_ || picture_image_ != grab_picture_image_)) {
        grab_picture_ = picture_;
        grab_picture_image_ = picture_image_;
        grab_cursor_ = picture_;
        grab_image_ = picture_image_;
    }
    target.cursor = CursorShape::kHidden;
    if (options_.cursor_visible_while_grabbed) {
        if (!native) {
            target.cursor = grab_cursor_;
            target.image = grab_image_;
        } else if (free_shape != CursorShape::kHidden) {
            target.settles = true;
            if (shown_.grabbed && shown_.centered && context.frame - centred_frame_ >= kCentreSettleFrames) {
                target.cursor = free_shape;
                target.image = free_image;
            }
        }
    }
    return Order(target, true, context);
}

GrabPlan GrabPolicy::Order(const Target& target, bool restore, const GrabContext& context) {
    GrabPlan plan;
    plan.ms = context.ms;
    plan.frame = context.frame;
    plan.size = context.size;
    plan.next = shown_;
    const bool center = target.relative && target.center;
    if (target.relative == shown_.grabbed && target.cursor == shown_.cursor && target.image == shown_.image &&
        center == shown_.centered) {
        const bool resized = center && context.size != centred_size_;
        const bool settling = center && target.settles && context.frame > centre_pass_frame_ &&
                              context.frame - centred_frame_ < kCentreSettleFrames;
        if (!recentring_ || (!resized && !settling)) return plan;
        plan.order = MouseOrder{true, true, target.cursor, target.image, std::nullopt, std::nullopt, false, true};
        plan.order->settling = target.settles && target.cursor == CursorShape::kHidden;
        if (shown_.anchor) plan.fallback.restore = Clamp(*shown_.anchor, context.size);
        return plan;
    }
    MouseOrder order{target.relative, center, target.cursor, target.image, std::nullopt, std::nullopt, false, false};
    order.settling = target.settles && target.cursor == CursorShape::kHidden;
    std::optional<WindowPoint> anchor = shown_.anchor;
    bool anchor_is_centre = shown_.anchor_is_centre;
    if (target.relative && !shown_.grabbed) {
        const std::optional<WindowPoint> start = !center && press_at_ ? press_at_ : context.pointer;
        anchor = start ? std::optional(Clamp(*start, context.size)) : std::nullopt;
        anchor_is_centre = false;
        order.anchor = anchor;
        press_at_.reset();
    }
    if (shown_.grabbed && shown_.centered && !center) {
        anchor = Centre(context.size);
        anchor_is_centre = true;
    }
    const bool restoring = shown_.grabbed && restore && anchor.has_value();
    if (!target.relative && restoring) {
        order.restore = Clamp(*anchor, context.size);
        order.announce_restore = anchor_is_centre;
    }
    plan.fallback.restore = order.restore;
    plan.fallback.announce_restore = order.announce_restore;
    if (!plan.fallback.restore && restoring) {
        plan.fallback.restore = Clamp(*anchor, context.size);
        plan.fallback.announce_restore = anchor_is_centre;
    }
    plan.next = MouseState{
        target.relative,
        center,
        target.cursor,
        target.image,
        target.relative ? anchor : std::nullopt,
        target.relative && anchor_is_centre};
    plan.order = std::move(order);
    return plan;
}

GrabNotes GrabPolicy::Settle(const GrabPlan& plan, bool applied) {
    GrabNotes notes;
    if (!plan.order) return notes;
    const bool was_grabbed = shown_.grabbed;
    const bool was_visible = shown_.cursor != CursorShape::kHidden;
    if (!applied) {
        if (was_grabbed) {
            release_motion_pending_ = true;
            released_ms_ = plan.ms;
            notes.grab_ended = true;
        }
        shown_ = MouseState{};
        return notes;
    }
    if (plan.next.grabbed != was_grabbed) {
        release_motion_pending_ = !plan.next.grabbed;
        released_ms_ = plan.ms;
        (plan.next.grabbed ? notes.grab_started : notes.grab_ended) = true;
    }
    if (plan.next.centered && (!shown_.centered || plan.size != centred_size_)) {
        recenter_pending_ = true;
        centred_frame_ = plan.frame;
        centred_size_ = plan.size;
    }
    if (plan.next.centered) centre_pass_frame_ = plan.frame;
    shown_ = plan.next;
    const bool visible = shown_.cursor != CursorShape::kHidden;
    if (visible != was_visible) (visible ? notes.cursor_shown : notes.cursor_hidden) = true;
    return notes;
}

bool GrabPolicy::TakeReleaseMotion(std::uint64_t event_ms, bool moved) {
    if (!release_motion_pending_ || !moved || event_ms < released_ms_) return false;
    release_motion_pending_ = false;
    return true;
}

bool GrabPolicy::TakeRecenter() { return std::exchange(recenter_pending_, false); }

std::optional<WindowPoint> GrabPolicy::RestsAt() const {
    if (!shown_.grabbed) return std::nullopt;
    if (shown_.centered) return Centre(centred_size_);
    return shown_.anchor;
}

std::optional<WindowPoint> GrabPolicy::HeldAt() const {
    if (shown_.cursor == CursorShape::kHidden) return std::nullopt;
    return RestsAt();
}

MouseGrab::MouseGrab(MouseDevice& device, GrabClock clock, GrabOptions options)
    : device_(device), clock_(std::move(clock)), policy_(options) {}

MouseGrab::~MouseGrab() { Shutdown(); }

std::optional<MouseLock> MouseGrab::AskClient() {
    MouseLock lock;
    if (lock_query_.Call(&lock).value_or(false)) return lock;
    return std::nullopt;
}

bool MouseGrab::Tick() { return Step(GrabEvent{GrabCause::kTick, AskClient(), {}}); }

bool MouseGrab::Recentre() { return Step(GrabEvent{GrabCause::kRecentre, AskClient(), {}}); }

bool MouseGrab::FocusGained() { return Step(GrabEvent{GrabCause::kFocusGained, AskClient(), {}}); }

bool MouseGrab::RightButton(bool pressed, WindowPoint at) {
    return Step(GrabEvent{pressed ? GrabCause::kRightPress : GrabCause::kRightRelease, std::nullopt, at});
}

bool MouseGrab::FocusLost() { return Step(GrabEvent{GrabCause::kFocusLost, std::nullopt, {}}); }

bool MouseGrab::PointerEntered() { return Step(GrabEvent{GrabCause::kPointerEntered, AskClient(), {}}); }

void MouseGrab::Pin() {
    const std::optional<WindowPoint> at = policy_.RestsAt();
    const bool held = !at || device_.Hold(*at);
    if (!device_.Landing()) {
        astray_.reset();
        away_ = false;
    }
    if (held) return;
    GrabPlan lost;
    lost.order = MouseOrder{};
    lost.ms = clock_.now_ms();
    if (policy_.Settle(lost, false).grab_ended) std::fputs("  [input] SDL relative pointer capture released\n", stderr);
}

WindowPoint MouseGrab::LandingMotion(WindowPoint at, WindowPoint delta) {
    if (!device_.Landing()) return delta;
    const std::optional<WindowPoint> centre = policy_.RestsAt();
    const std::optional<WindowPoint> old = astray_ ? astray_ : policy_.shown().anchor;
    if (!centre || !old) return delta;
    const auto length = [](WindowPoint by) { return std::hypot(by.x, by.y); };
    const WindowPoint from_centre{at.x - centre->x, at.y - centre->y};
    const WindowPoint from_old{at.x - old->x, at.y - old->y};
    const bool was_away = std::exchange(away_, length(from_old) < length(from_centre));
    if (away_) astray_ = at;
    if (!away_ && !was_away) return delta;
    const WindowPoint moved = away_ ? from_old : from_centre;
    return length(moved) < length(delta) ? moved : delta;
}

bool MouseGrab::Shutdown() {
    lock_query_.Detach();
    return Step(GrabEvent{GrabCause::kShutdown, std::nullopt, {}});
}

bool MouseGrab::Step(GrabEvent event) {
    const MouseSense sense = device_.Sense();
    const GrabContext context{
        in_game_.load(std::memory_order_relaxed),
        clock_.presented_frames(),
        clock_.now_ms(),
        sense.pointer,
        sense.size,
        sense.inside};
    const GrabPlan plan = policy_.Plan(event, context);
    if (!plan.order) return true;
    const bool applied = device_.Apply(*plan.order);
    if (!applied) device_.Apply(plan.fallback);
    const GrabNotes notes = policy_.Settle(plan, applied);
    if (notes.grab_started) std::fputs("  [input] SDL relative pointer capture enabled\n", stderr);
    if (notes.grab_ended) std::fputs("  [input] SDL relative pointer capture released\n", stderr);
    if (notes.cursor_shown) std::fputs("  [input] SDL system cursor shown\n", stderr);
    if (notes.cursor_hidden) std::fputs("  [input] SDL system cursor hidden\n", stderr);
    return applied;
}

}
