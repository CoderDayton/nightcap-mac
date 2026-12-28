// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <string>

namespace nightcap::platform {

struct QuitEvent {};
struct AudioDevicesChangedEvent {};
struct KeyboardLayoutChangedEvent {};

enum class WindowChange : std::uint8_t {
    kResized,
    kPixelSizeChanged,
    kDisplayScaleChanged,
    kDisplayChanged,
    kEnterFullscreen,
    kLeaveFullscreen,
    // The window system wants a frame committed; its size may be held back until then.
    kExposed,
};

struct WindowResizedEvent {
    WindowChange change = WindowChange::kResized;
    int logical_width = 0;
    int logical_height = 0;
    int pixel_width = 0;
    int pixel_height = 0;
    float display_scale = 1.0f;
};

struct WindowMovedEvent {
    int x = 0;
    int y = 0;
};

struct WindowMinimizedEvent {
    bool minimized = false;
};

struct WindowFocusEvent {
    bool focused = false;
};

// A drop from another app comes as one event per file or line of text, then kDone.
enum class DropPart : std::uint8_t { kFile, kText, kDone };

struct DropEvent {
    DropPart part = DropPart::kDone;
    float x = 0.0f;
    float y = 0.0f;
    std::string data;
};

}
