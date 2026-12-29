// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ak_menu_names.h"

#include <cmath>
#include <utility>

namespace nightcap::darwin::ak {

namespace {

bool same_name(const std::optional<MenuNameClicks::Spot>& a, const MenuNameClicks::Spot& b) {
    constexpr double kNameWidth = 30, kRowHeight = 40;
    return a && a->window == b.window && a->y < kRowHeight && b.y < kRowHeight && std::abs(a->x - b.x) <= kNameWidth;
}

}  // namespace

void MenuNameClicks::pointer_at(Spot at) {
    pointer_ = at;
    if (unanswered_ && !same_name(unanswered_, at)) forget();
}

void MenuNameClicks::pressed(Spot at, bool menu_open) {
    pointer_ = at;
    const std::optional<Spot> closed = std::exchange(closed_, std::nullopt);
    forget();
    if (menu_open) {
        if (same_name(opened_, at)) closed_ = at;
    } else if (same_name(closed, at)) {
        unanswered_ = at;
    }
}

void MenuNameClicks::released(Time now) {
    if (unanswered_) repeat_at_ = now + kMenuOpensWithin;
}

void MenuNameClicks::menu_opened(Id over) {
    forget();
    closed_.reset();
    opened_ = pointer_ && pointer_->window == over ? pointer_ : std::nullopt;
}

void MenuNameClicks::forget() {
    unanswered_.reset();
    repeat_at_.reset();
}

std::optional<MenuNameClicks::Spot> MenuNameClicks::due(Time now) {
    if (!repeat_at_ || now < *repeat_at_) return std::nullopt;
    repeat_at_.reset();
    return std::exchange(unanswered_, std::nullopt);
}

}  // namespace nightcap::darwin::ak
