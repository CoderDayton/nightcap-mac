// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// A drag between this app's windows that the compositor runs. While a button is held, Wayland tells only the pressed
// window about the pointer; in such a drag, each window hears when the pointer is over it. On X11 the app runs it and
// the icon is up to the cursor. Main thread only.

#ifndef NIGHTCAP_GRAPHICS_WINDOW_DRAG_H_
#define NIGHTCAP_GRAPHICS_WINDOW_DRAG_H_

#include <SDL3/SDL_video.h>

#include <cstdint>
#include <span>
#include <vector>

namespace nightcap::graphics {

struct DragStep {
    enum class Kind : std::uint8_t { kOver, kOutside, kDropped, kCancelled };
    Kind kind;
    SDL_WindowID window = 0;  // of kOver and kDropped
    double x = 0, y = 0;
};

struct DragIcon {
    std::span<const unsigned char> rgba;
    int width = 0, height = 0, hot_x = 0, hot_y = 0;
};

// Starting a drag needs to have seen the press, so this comes before it. Does nothing outside Wayland and X11.
void WatchForWindowDrags(SDL_Window* any);
// False with no button down or no other window to drop on. True is only a request, which the compositor may ignore.
bool StartWindowDrag(const DragIcon& icon);
// The compositor has taken the pointer. SDL reports its buttons as released, which they aren't.
bool WindowDragRuns();
bool WindowDragStarted();
void AcceptWindowDrag(bool accept);
// Call after SDL's events were handled.
std::vector<DragStep> TakeWindowDragSteps();
void CancelWindowDrag();
// Has the desktop move the window, or resize it from an edge, until the held button is released. SDL then reports the
// button as released early. For `x` and `y`, -1 is the left or top edge and 1 the right or bottom. False when the
// desktop can't, as on X11, where an app moves its windows itself.
bool MoveWindowWithPointer(SDL_Window* window);
bool ResizeWindowWithPointer(SDL_Window* window, int x, int y);
void CloseWindowDrags();

}  // namespace nightcap::graphics

#endif
