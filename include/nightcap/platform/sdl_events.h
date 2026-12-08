// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>

#include "nightcap/platform/event.h"

union SDL_Event;
struct SDL_Window;

namespace nightcap::platform {

class RelativeModeTracker final {
public:
    using ModeQuery = bool (*)(std::uint32_t window_id);

    explicit RelativeModeTracker(ModeQuery query = nullptr);
    ~RelativeModeTracker();
    RelativeModeTracker(const RelativeModeTracker&) = delete;
    RelativeModeTracker& operator=(const RelativeModeTracker&) = delete;

    void Observe(const SDL_Event& event);
    bool RelativeFor(const SDL_Event& event) const;

private:
    struct Mark {
        std::uint64_t timestamp_ns = 0;
        std::uint32_t type = 0;
        std::uint32_t window_id = 0;
        bool relative = false;
        bool used = false;
    };
    static constexpr std::size_t kMarks = 256;

    ModeQuery query_;
    mutable std::mutex mutex_;
    std::array<Mark, kMarks> marks_{};
    std::size_t next_ = 0;
    bool watching_ = false;
};

bool ConvertSdlEvent(SDL_Window* window, const SDL_Event& source, bool relative, PlatformEvent* destination);

}
