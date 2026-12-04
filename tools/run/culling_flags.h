// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string_view>
#include <vector>

namespace nightcap::run {

// The client's switches for CPU occlusion culling (parts, models, terrain). Roblox's allowlist drops
// them, so the client must be told to accept each. Nightcap sets none: they apply only when the user does.
std::vector<std::string_view> CullingFlagNames();

}
