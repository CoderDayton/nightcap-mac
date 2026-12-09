// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "window/mouse_grab.h"

struct SDL_Cursor;
struct SDL_Window;

namespace nightcap::window {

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

    std::array<SDL_Cursor*, 3> system_{};
    std::vector<Custom> custom_;
    SDL_Cursor* in_use_ = nullptr;
};

class SdlMouse final : public MouseDevice {
public:
    SdlMouse(SDL_Window* window, bool wayland) : window_(window), wayland_(wayland) {}

    bool Apply(const MouseOrder& order) override;
    MouseSense Sense() override;
    void Hold(WindowPoint at) override;

private:
    WindowSize Size();
    bool ApplyMode(const MouseOrder& order);
    void ApplyCursor(const MouseOrder& order);

    SDL_Window* window_;
    bool wayland_;
    bool relative_ = false;
    bool centered_ = false;
    SDL_Cursor* shown_ = nullptr;
    SdlCursorCache cursors_;
};

}
