// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

#include "nightcap/platform/cursor.h"
#include "window/client_hook.h"

namespace nightcap::window {

struct MouseLock {
    bool center = false;
    bool current_position = false;
    std::uint64_t place_warps = 0;
    // The lock also holds a focused window that isn't the game's.
    bool any_window = false;
};

using MouseLockQueryCallback = bool (*)(void* context, MouseLock* lock);

enum class CursorShape : std::uint8_t {
    kHidden,
    kArrow,
    kPointer,
    kText,
    kCustom,
    kCrosshair,
    kResizeEastWest,
    kResizeNorthSouth,
    kResizeNeSw,
    kResizeNwSe,
    kNotAllowed,
    kMove,
    kOpenHand,
    kClosedHand,
};

using CursorImagePtr = std::shared_ptr<const CursorImage>;

struct WindowPoint {
    float x = 0.0F;
    float y = 0.0F;
    bool operator==(const WindowPoint&) const = default;
};

struct WindowSize {
    float width = 0.0F;
    float height = 0.0F;
    bool operator==(const WindowSize&) const = default;
};

struct MouseOrder {
    bool relative = false;
    bool center = false;
    CursorShape cursor = CursorShape::kArrow;
    CursorImagePtr image;
    std::optional<WindowPoint> anchor;
    std::optional<WindowPoint> restore;
    bool announce_restore = false;
    bool recentre = false;
    // The cursor is hidden only until the pointer settles at the centre.
    bool settling = false;
};

struct MouseState {
    bool grabbed = false;
    bool centered = false;
    CursorShape cursor = CursorShape::kArrow;
    CursorImagePtr image;
    std::optional<WindowPoint> anchor;
    bool anchor_is_centre = false;
};

struct GrabContext {
    bool in_game = false;
    std::uint64_t frame = 0;
    std::uint64_t ms = 0;
    std::optional<WindowPoint> pointer;
    WindowSize size;
    bool inside = true;
};

enum class GrabCause : std::uint8_t {
    kTick,
    kFocusGained,
    kFocusLost,
    kPointerEntered,
    kRightPress,
    kRightRelease,
    kRecentre,
    kShutdown
};

struct GrabEvent {
    GrabCause cause = GrabCause::kTick;
    std::optional<MouseLock> lock;
    WindowPoint at;
};

struct GrabPlan {
    std::optional<MouseOrder> order;
    MouseOrder fallback;
    MouseState next;
    std::uint64_t ms = 0;
    std::uint64_t frame = 0;
    WindowSize size;
};

struct GrabNotes {
    bool grab_started = false;
    bool grab_ended = false;
    bool cursor_shown = false;
    bool cursor_hidden = false;
};

struct GrabOptions {
    bool cursor_visible_while_grabbed = false;
};

class GrabPolicy final {
public:
    static constexpr std::uint64_t kUnlockGraceFrames = 3;
    static constexpr std::uint64_t kUnlockGraceMs = 250;
    static constexpr std::uint64_t kCentreSettleFrames = 8;
    static constexpr std::uint64_t kPositionLockFrames = 10;
    static constexpr std::uint64_t kPositionLockMs = 150;

    explicit GrabPolicy(GrabOptions options = {}) : options_(options) {}

    void ReportCursor(CursorShape shape, CursorImagePtr image, bool hidden = false);
    GrabPlan Plan(const GrabEvent& event, const GrabContext& context);
    GrabNotes Settle(const GrabPlan& plan, bool applied);

    bool TakeReleaseMotion(std::uint64_t event_ms, bool moved);
    bool TakeRecenter();
    // Where the pointer should be when the grab ends.
    std::optional<WindowPoint> RestsAt() const;
    // Where a visible cursor should stay while grabbed: the centre or where the drag began.
    std::optional<WindowPoint> HeldAt() const;

    const MouseState& shown() const { return shown_; }
    bool focused() const { return focused_; }

private:
    struct Target {
        bool relative = false;
        bool center = false;
        CursorShape cursor = CursorShape::kArrow;
        CursorImagePtr image;
        bool settles = false;
    };
    struct Moment {
        std::uint64_t frame = 0;
        std::uint64_t ms = 0;
    };

    GrabPlan Decide(const GrabContext& context);
    GrabPlan Release(bool restore, const GrabContext& context);
    GrabPlan Order(const Target& target, bool restore, const GrabContext& context);

    GrabOptions options_;
    bool focused_ = false;
    bool right_held_ = false;
    bool pan_latched_ = false;
    std::optional<MouseLock> lock_;
    std::optional<WindowPoint> press_at_;
    std::optional<Moment> unlocked_since_;
    std::optional<Moment> position_since_;
    std::uint64_t seen_place_warps_ = 0;
    bool position_held_ = false;
    CursorShape reported_ = CursorShape::kHidden;
    CursorImagePtr reported_image_;
    CursorShape picture_ = CursorShape::kHidden;
    CursorImagePtr picture_image_;
    CursorShape grab_cursor_ = CursorShape::kArrow;
    CursorImagePtr grab_image_;
    CursorShape grab_picture_ = CursorShape::kHidden;
    CursorImagePtr grab_picture_image_;
    MouseState shown_;
    bool release_motion_pending_ = false;
    std::uint64_t released_ms_ = 0;
    bool recenter_pending_ = false;
    std::uint64_t centred_frame_ = 0;
    WindowSize centred_size_;
    bool recentring_ = false;
    std::uint64_t centre_pass_frame_ = 0;
};

struct MouseSense {
    std::optional<WindowPoint> pointer;
    WindowSize size;
    bool inside = true;
};

class MouseDevice {
public:
    virtual ~MouseDevice() = default;
    virtual bool Apply(const MouseOrder& order) = 0;
    virtual MouseSense Sense() = 0;
    // False when the device has lost a grab it was holding.
    virtual bool Hold(WindowPoint) { return true; }
    // True while a centre lock waits for its warp: the pointer is still free and may be where it was.
    virtual bool Landing() const { return false; }
};

struct GrabClock {
    std::function<std::uint64_t()> presented_frames;
    std::function<std::uint64_t()> now_ms;
};

class MouseGrab final {
public:
    MouseGrab(MouseDevice& device, GrabClock clock, GrabOptions options = {});
    ~MouseGrab();
    MouseGrab(const MouseGrab&) = delete;
    MouseGrab& operator=(const MouseGrab&) = delete;

    bool AttachLockQuery(MouseLockQueryCallback callback, void* context) {
        return lock_query_.Attach(callback, context);
    }
    void DetachLockQuery() { lock_query_.Detach(); }
    void SetInGame(bool in_game) { in_game_.store(in_game, std::memory_order_relaxed); }
    void ReportCursor(CursorShape shape, CursorImagePtr image, bool hidden = false) {
        policy_.ReportCursor(shape, std::move(image), hidden);
    }

    bool Tick();
    bool Recentre();
    bool RightButton(bool pressed, WindowPoint at);
    bool FocusGained();
    bool FocusLost();
    bool PointerEntered();
    bool Shutdown();
    // Call after the events are drained: relative motion moves SDL's own copy of the pointer.
    void Pin();

    bool TakeReleaseMotion(std::uint64_t event_ms, bool moved) { return policy_.TakeReleaseMotion(event_ms, moved); }
    bool TakeRecenter() { return policy_.TakeRecenter(); }
    // The hand's share of an absolute motion while a centre lock lands. SDL measures from its own warp, so an event sent
    // before that warp reached the pointer carries the whole way back, and the warp's own report the whole way there.
    WindowPoint LandingMotion(WindowPoint at, WindowPoint delta);
    std::optional<WindowPoint> HeldAt() const { return policy_.HeldAt(); }

    const MouseState& shown() const { return policy_.shown(); }
    bool focused() const { return policy_.focused(); }

private:
    bool Step(GrabEvent event);
    std::optional<MouseLock> AskClient();

    MouseDevice& device_;
    GrabClock clock_;
    GrabPolicy policy_;
    ClientHook<bool, MouseLock*> lock_query_;
    std::atomic<bool> in_game_{false};
    // Where this landing last saw the pointer still short of the centre, and whether that was the latest motion.
    std::optional<WindowPoint> astray_;
    bool away_ = false;
};

}
