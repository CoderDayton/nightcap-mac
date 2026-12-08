// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <SDL3/SDL.h>

#include "nightcap/platform/sdl_events.h"

namespace nightcap::platform {
namespace {

bool WindowIsRelative(std::uint32_t window_id) {
    SDL_Window* window = window_id != 0 ? SDL_GetWindowFromID(window_id) : nullptr;
    return window != nullptr && SDL_GetWindowRelativeMouseMode(window);
}

bool FromPointer(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL: return true;
    default: return false;
    }
}

bool Forward(void* tracker, SDL_Event* event) {
    static_cast<RelativeModeTracker*>(tracker)->Observe(*event);
    return true;
}

}

RelativeModeTracker::RelativeModeTracker(ModeQuery query)
    : query_(query != nullptr ? query : &WindowIsRelative), watching_(SDL_AddEventWatch(&Forward, this)) {}

RelativeModeTracker::~RelativeModeTracker() {
    if (watching_) SDL_RemoveEventWatch(&Forward, this);
}

void RelativeModeTracker::Observe(const SDL_Event& event) {
    if (!FromPointer(event)) return;
    Mark seen;
    seen.timestamp_ns = event.common.timestamp;
    seen.type = event.type;
    seen.window_id = event.motion.windowID;
    seen.relative = query_(seen.window_id);
    seen.used = true;
    const std::lock_guard lock(mutex_);
    marks_[next_] = seen;
    next_ = (next_ + 1) % kMarks;
}

bool RelativeModeTracker::RelativeFor(const SDL_Event& event) const {
    if (!FromPointer(event)) return false;
    const std::uint32_t window_id = event.motion.windowID;
    {
        const std::lock_guard lock(mutex_);
        for (std::size_t age = 1; age <= kMarks; ++age) {
            const Mark& mark = marks_[(next_ + kMarks - age) % kMarks];
            if (!mark.used) break;
            const bool same = mark.timestamp_ns == event.common.timestamp && mark.type == event.type;
            if (same && mark.window_id == window_id) return mark.relative;
        }
    }
    return query_(window_id);
}

}
