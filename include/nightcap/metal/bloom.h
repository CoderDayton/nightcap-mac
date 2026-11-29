// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_METAL_BLOOM_H_
#define NIGHTCAP_METAL_BLOOM_H_

#include <filesystem>

namespace nightcap::metal {

// Draws Roblox's bloom at `percent` of the intensity each game sets, 0 to
// 100, and only from parts brighter than `threshold_percent` of white, when
// that is above the game's own threshold. The bloom shaders are found in the
// client's shader pack, `pack`; at 100 and 0 nothing is read or changed.
// Call before the client makes pipelines.
void SetBloom(int percent, int threshold_percent, const std::filesystem::path& pack);

}

#endif
