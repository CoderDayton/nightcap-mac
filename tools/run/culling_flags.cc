// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "culling_flags.h"

namespace nightcap::run {

std::vector<std::string_view> CullingFlagNames() {
  return {"DFFlagDebugDisableFastClusterOcclusionCulling", "DFFlagDebugDisableModelClusterOcclusionCulling",
          "FFlagDebugDisableSmoothClusterOcclusionCulling"};
}

}
