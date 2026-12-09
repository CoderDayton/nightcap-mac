// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>
#include <vector>

#include "nightcap/platform/cursor.h"
#include "window/mouse_grab.h"

namespace nightcap::window {

// Roblox's standard cursors, recognised by their pixels so the desktop's can stand in for them.
class StockCursors final {
public:
    bool Add(const char* png, CursorShape shape);
    std::optional<CursorShape> Match(const CursorImage& image) const;

private:
    struct Stock {
        CursorImage image;
        CursorShape shape;
    };
    std::vector<Stock> stock_;
};

}
