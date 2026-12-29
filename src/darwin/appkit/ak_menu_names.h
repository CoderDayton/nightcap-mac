// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <chrono>
#include <optional>

#include "ak.h"

namespace nightcap::darwin::ak {

// Studio's File and Edit menus close on the press on their name, and Studio sometimes misses that click. It then still
// counts the menu as open, and the next click on the name only corrects that. This finds that next click, so it can be
// repeated. Points are from the top left of the window's content.
class MenuNameClicks {
public:
    using Time = std::chrono::steady_clock::time_point;
    struct Spot {
        Id window = nullptr;
        double x = 0, y = 0;
    };
    static constexpr std::chrono::milliseconds kMenuOpensWithin{250};
    static constexpr std::chrono::milliseconds kHeldFor{50};

    void pointer_at(Spot at);
    void pressed(Spot at, bool menu_open);
    void released(Time now);
    void menu_opened(Id over);
    void forget();
    bool waiting() const { return repeat_at_.has_value(); }
    // The click to repeat, once.
    std::optional<Spot> due(Time now);

private:
    std::optional<Spot> pointer_, opened_, closed_, unanswered_;
    std::optional<Time> repeat_at_;
};

}  // namespace nightcap::darwin::ak
