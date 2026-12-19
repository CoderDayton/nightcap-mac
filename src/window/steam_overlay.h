// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <SDL3/SDL.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace nightcap::window {

// Steam's overlay finds its hotkey and its input in X11 events. A native Wayland window produces none, so
// the bridge maps a hidden XWayland window that stands in for the game and replays the game's input on it.
// Steam's Vulkan layer already draws on Wayland swapchains; only input is missing.

struct SteamInput {
    enum class Kind : std::uint8_t { kKeyPress, kKeyRelease, kButtonPress, kButtonRelease, kMotion };
    Kind kind = Kind::kMotion;
    unsigned int detail = 0;  // X keycode or button number
    unsigned int state = 0;   // X modifier and button mask, as it was before the event
    int x = 0;
    int y = 0;
    std::uint32_t time_ms = 0;
};

struct SteamPointer {
    int x = 0;
    int y = 0;
    unsigned int buttons = 0;  // X button mask
};

struct SteamInputBatch {
    std::array<SteamInput, 8> events{};
    std::size_t count = 0;
};

// The X11 events Steam would get for one SDL input event; none for anything else. Positions are in
// window pixels, as X11 reports them.
SteamInputBatch ToSteamInput(const SDL_Event& event, float density, SteamPointer& pointer);

class SteamOverlayBridge final {
public:
    // Null unless Steam preloaded its overlay renderer and XWayland answers. Call only for a native
    // Wayland window.
    static std::unique_ptr<SteamOverlayBridge> Open();
    ~SteamOverlayBridge();
    SteamOverlayBridge(const SteamOverlayBridge&) = delete;
    SteamOverlayBridge& operator=(const SteamOverlayBridge&) = delete;

    void Focus(bool focused);
    // True when Steam took the event; the game must not see it then.
    bool Take(const SDL_Event& event, float density);
    // Steam took the last input event, so its overlay holds input.
    bool open() const { return open_; }

    struct Link;

private:
    explicit SteamOverlayBridge(std::unique_ptr<Link> link);

    std::unique_ptr<Link> link_;
    SteamPointer pointer_;
    bool focused_ = false;
    bool open_ = false;
};

}
