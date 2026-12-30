// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "window/held_motion.h"
#include "window/mouse_grab.h"

struct SDL_Cursor;
struct SDL_Window;

namespace nightcap::window {

// Where the hand cursors ask for the desktop's theme, the first time one shows.
void ReadCursorThemeWith(CursorTheme (*read)());

class SdlCursorCache final {
public:
    static constexpr std::size_t kCustomLimit = 16;

    SdlCursorCache() = default;
    ~SdlCursorCache();
    SdlCursorCache(const SdlCursorCache&) = delete;
    SdlCursorCache& operator=(const SdlCursorCache&) = delete;

    SDL_Cursor* Resolve(CursorShape shape, const CursorImagePtr& image);
    std::size_t custom_count() const { return custom_.size(); }

private:
    struct Custom {
        CursorImagePtr image;
        std::uint64_t digest = 0;
        SDL_Cursor* cursor = nullptr;
    };

    SDL_Cursor* System(CursorShape shape);
    SDL_Cursor* Build(const CursorImagePtr& image);

    std::array<SDL_Cursor*, static_cast<std::size_t>(CursorShape::kClosedHand) + 1> system_{};
    std::vector<Custom> custom_;
    SDL_Cursor* in_use_ = nullptr;
};

// The cursor over a window the grab policy doesn't drive. Restore puts back what was there before.
class OutsideCursor final {
public:
    void Show(CursorShape shape, const CursorImagePtr& image, bool hidden);
    void Restore();

private:
    SdlCursorCache cache_;
    SDL_Cursor* before_ = nullptr;
    bool was_visible_ = true;
    bool shown_ = false;
};

// The client's mouse lock over such a window: the pointer stays where it was and only its motion is reported.
class OutsideLock final {
public:
    // `window` is the one to hold, null for none. Called before each event pump.
    void Follow(SDL_Window* window, bool xwayland);
    // SDL moves its own copy of the pointer with the motion, and ends relative mode at that copy. Called after a pump.
    void Pin();
    void Release();
    SDL_Window* window() const { return window_; }
    // How far a motion event of the held window moved the pointer, or nothing for one to drop.
    std::optional<WindowPoint> Motion(WindowPoint at, WindowPoint delta) { return motion_.Take(at, delta, anchor_); }

private:
    SDL_Window* window_ = nullptr;
    WindowPoint anchor_;
    HeldMotion motion_;
};

class SdlMouse final : public MouseDevice {
public:
    // `veil_settling`: gamescope takes motion under a hidden cursor as the cursor being gone, and motion under a lock
    // never brings it back, so a settling cursor is shown nearly transparent instead.
    SdlMouse(SDL_Window* window, bool wayland, bool xwayland = false, bool veil_settling = false)
        : window_(window), wayland_(wayland), xwayland_(xwayland), veil_settling_(veil_settling) {}

    bool Apply(const MouseOrder& order) override;
    MouseSense Sense() override;
    bool Hold(WindowPoint at) override;
    bool Landing() const override { return landing_; }

private:
    // KWin lifts a pointer lock with the window's pending commit but applies a warp at once, so a centre warp
    // right after an unlock can land on the old lock and be dropped. On Wayland a centre lock waits this long
    // after an unlock, warping on every pass, before it locks again.
    static constexpr std::uint64_t kUnlockLandNs = 100'000'000;
    // Longest wait for the GPU before that lock; past it the lock goes ahead anyway. Covers three frames at 20 fps.
    static constexpr std::uint64_t kSettleNs = 150'000'000;

    WindowSize Size();
    bool ApplyMode(const MouseOrder& order);
    void ApplyCursor(const MouseOrder& order);
    bool Veils(const MouseOrder& order) const { return veil_settling_ && order.settling; }
    bool Unlocking() const;
    bool Land(WindowPoint at);

    SDL_Window* window_;
    bool wayland_;
    bool xwayland_;
    bool veil_settling_;
    bool relative_ = false;
    bool centered_ = false;
    // Relative mode wanted but held off until Land() takes it, at the next Hold() once the last unlock has landed.
    bool landing_ = false;
    std::uint64_t unlocked_ns_ = 0;
    SDL_Cursor* shown_ = nullptr;
    SdlCursorCache cursors_;
};

}
