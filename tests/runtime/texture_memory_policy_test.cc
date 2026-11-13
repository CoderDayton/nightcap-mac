// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/texture_memory_policy.h"

#include <gtest/gtest.h>

#include <cstdint>

namespace nightcap::runtime {
namespace {

constexpr std::uint64_t kMebibyte = 1024U * 1024U;

TEST(TextureMemoryPolicyTest, LeavesTheDefaultOnSmallHosts) {
  EXPECT_EQ(CalculateTextureMemoryBudgetBytes(0), 0U);
  EXPECT_EQ(CalculateTextureMemoryBudgetBytes(1024U * kMebibyte), 0U);
  EXPECT_EQ(CalculateTextureMemoryBudgetBytes(2047U * kMebibyte), 0U);
}

TEST(TextureMemoryPolicyTest, SizesABudgetForFourGigabyteHosts) {
  EXPECT_EQ(CalculateTextureMemoryBudgetBytes(3800U * kMebibyte), 475U * kMebibyte);
  EXPECT_EQ(CalculateTextureMemoryBudgetBytes(2048U * kMebibyte), 256U * kMebibyte);
}

TEST(TextureMemoryPolicyTest, SizesAClampedShareOfHostMemory) {
  EXPECT_EQ(CalculateTextureMemoryBudgetBytes(4096U * kMebibyte), 512U * kMebibyte);
  EXPECT_EQ(CalculateTextureMemoryBudgetBytes(8192U * kMebibyte), 1024U * kMebibyte);
  EXPECT_EQ(CalculateTextureMemoryBudgetBytes(65536U * kMebibyte), 1536U * kMebibyte);
}

TEST(TextureMemoryPolicyTest, ReadsHostMemory) { EXPECT_GT(DetectHostMemoryBytes(), 0U); }

}
}
