// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

#include "nightcap/base/cursor_image.h"
#include "window/client_hook.h"

namespace nightcap::window {

struct MouseLock {
  bool center = false;
  bool current_position = false;
};

using MouseLockQueryCallback = bool (*)(void* context, MouseLock* lock);

enum class CursorShape : std::uint8_t { kHidden, kArrow, kPointer, kText, kCustom };

using CursorImagePtr = std::shared_ptr<const CursorImage>;

struct WindowPoint {
  float x = 0.0F;
  float y = 0.0F;
  bool operator==(const WindowPoint&) const = default;
};

struct WindowSize {
  float width = 0.0F;
  float height = 0.0F;
};

struct MouseOrder {
  bool relative = false;
  bool center = false;
  CursorShape cursor = CursorShape::kArrow;
  CursorImagePtr image;
  std::optional<WindowPoint> anchor;
  std::optional<WindowPoint> restore;
  bool announce_restore = false;
  bool recenter = false;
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
};

enum class GrabCause : std::uint8_t {
  kTick,
  kFocusGained,
  kFocusLost,
  kPointerEntered,
  kKeyPressed,
  kRightPress,
  kRightRelease,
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

  explicit GrabPolicy(GrabOptions options = {}) : options_(options) {}

  void ReportCursor(CursorShape shape, CursorImagePtr image);
  GrabPlan Plan(const GrabEvent& event, const GrabContext& context);
  GrabNotes Settle(const GrabPlan& plan, bool applied);

  bool TakeReleaseMotion(std::uint64_t event_ms, bool moved);
  bool TakeRecenter();

  const MouseState& shown() const { return shown_; }
  bool focused() const { return focused_; }

 private:
  struct Target {
    bool relative = false;
    bool center = false;
    CursorShape cursor = CursorShape::kArrow;
    CursorImagePtr image;
  };
  struct Moment {
    std::uint64_t frame = 0;
    std::uint64_t ms = 0;
  };

  GrabPlan Decide(const GrabContext& context);
  GrabPlan Recentre(const GrabContext& context);
  GrabPlan Release(bool restore, const GrabContext& context);
  GrabPlan Order(const Target& target, bool restore, const GrabContext& context);

  GrabOptions options_;
  bool focused_ = false;
  bool right_held_ = false;
  bool pan_latched_ = false;
  std::optional<MouseLock> lock_;
  std::optional<WindowPoint> press_at_;
  std::optional<Moment> unlocked_since_;
  CursorShape reported_ = CursorShape::kHidden;
  CursorImagePtr reported_image_;
  CursorShape grab_cursor_ = CursorShape::kArrow;
  CursorImagePtr grab_image_;
  MouseState shown_;
  bool release_motion_pending_ = false;
  std::uint64_t released_ms_ = 0;
  bool recenter_pending_ = false;
};

struct MouseSense {
  std::optional<WindowPoint> pointer;
  WindowSize size;
};

class MouseDevice {
 public:
  virtual ~MouseDevice() = default;
  virtual bool Apply(const MouseOrder& order) = 0;
  virtual MouseSense Sense() = 0;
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

  bool AttachLockQuery(MouseLockQueryCallback callback, void* context) { return lock_query_.Attach(callback, context); }
  void DetachLockQuery() { lock_query_.Detach(); }
  void SetInGame(bool in_game) { in_game_.store(in_game, std::memory_order_relaxed); }
  void ReportCursor(CursorShape shape, CursorImagePtr image) { policy_.ReportCursor(shape, std::move(image)); }

  bool Tick();
  bool RightButton(bool pressed, WindowPoint at);
  bool FocusGained();
  bool FocusLost();
  bool PointerEntered();
  bool KeyPressed();
  bool Shutdown();

  bool TakeReleaseMotion(std::uint64_t event_ms, bool moved) { return policy_.TakeReleaseMotion(event_ms, moved); }
  bool TakeRecenter() { return policy_.TakeRecenter(); }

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
};

}
