// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <vector>

#include "nightcap/darwin/appkit.h"
#include "nightcap/platform/event.h"

namespace nightcap::darwin::appkit {

// Keeps Roblox from disconnecting an idle player, which it does after 20 minutes without input.
class AntiAfk {
public:
    static constexpr std::uint64_t kQuietNs = 600ULL * 1'000'000'000ULL;

    // Restarts the wait on input that reaches the game.
    void Saw(const platform::PlatformEvent& event);
    // Appends a tap of Scroll Lock for `window` once kQuietNs has passed without input. True when it did.
    bool Tap(std::uint64_t now_ns, int window, std::vector<RawEvent>& out);

private:
    std::uint64_t last_ns_ = 0;
};

}
