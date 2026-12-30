// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <functional>
#include <string_view>
#include <vector>

#include "nightcap/overlay/spot.h"

namespace nightcap::overlay {

// A setting on an item's card: one of a few options, or without any a switch that is off at 0 and on at 1. The names must
// outlive the card.
struct Choice {
    std::string_view label;
    std::vector<std::string_view> options;
    std::size_t chosen = 0;
    friend bool operator==(const Choice&, const Choice&) = default;
};

// The settings edit mode changes. Called on the input thread, which also renders, so none may wait for the disk.
struct Controls {
    std::function<void()> toggled = {};  // edit mode has just opened or closed
    std::function<void(Item item, bool on)> turn = {};
    std::function<std::vector<Choice>(Item item)> choices = {};
    std::function<void(Item item, std::size_t choice, std::size_t option)> choose = {};
};

}
