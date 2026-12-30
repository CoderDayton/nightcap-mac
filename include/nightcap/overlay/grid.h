// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>

namespace nightcap::overlay {

// Lines run every 24 points out from the middle of the view, so both sides match. An item lines up by its near edge,
// or by its middle in the middle third. Along one axis, in pixels.
std::int32_t SnapToGrid(std::int32_t at, std::uint32_t size, std::uint32_t view, float scale);

}
