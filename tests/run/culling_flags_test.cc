// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "culling_flags.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace nightcap::run {
namespace {

// The prefix is part of the name: the client ignores a flag spelled with the wrong one.
TEST(CullingFlagsTest, AcceptsThePartModelAndTerrainOcclusionSwitches) {
  const std::vector<std::string_view> names = CullingFlagNames();
  for (const std::string_view name :
       {"DFFlagDebugDisableFastClusterOcclusionCulling", "DFFlagDebugDisableModelClusterOcclusionCulling",
        "FFlagDebugDisableSmoothClusterOcclusionCulling"}) {
    EXPECT_NE(std::ranges::find(names, name), names.end()) << name;
  }
  EXPECT_EQ(names.size(), 3u);
}

}
}
