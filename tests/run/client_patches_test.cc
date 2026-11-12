// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "client_patches.h"

#include <gtest/gtest.h>

#include <vector>

namespace nightcap::run {
namespace {

const std::int16_t kPattern[] = {0x55, 0x48, kAnyByte, kAnyByte, 0xc3};

TEST(FindUnique, MatchesThroughBytesThatDiffer) {
  const std::vector<unsigned char> code = {0x90, 0x55, 0x48, 0x12, 0x34, 0xc3, 0x90};
  EXPECT_EQ(find_unique(code, kPattern), 1U);
}

TEST(FindUnique, MatchesAtBothEnds) {
  const std::vector<unsigned char> start = {0x55, 0x48, 0, 0, 0xc3, 0x90};
  EXPECT_EQ(find_unique(start, kPattern), 0U);
  const std::vector<unsigned char> end = {0x90, 0x55, 0x48, 0, 0, 0xc3};
  EXPECT_EQ(find_unique(end, kPattern), 1U);
}

TEST(FindUnique, RefusesTwoMatches) {
  const std::vector<unsigned char> code = {0x55, 0x48, 1, 2, 0xc3, 0x55, 0x48, 3, 4, 0xc3};
  EXPECT_FALSE(find_unique(code, kPattern));
}

TEST(FindUnique, FindsNothingInOtherOrShortCode) {
  const std::vector<unsigned char> other = {0x55, 0x48, 1, 2, 0xc2, 0x55, 0x49, 3, 4, 0xc3};
  EXPECT_FALSE(find_unique(other, kPattern));
  const std::vector<unsigned char> cut = {0x55, 0x48, 1, 2};
  EXPECT_FALSE(find_unique(cut, kPattern));
  EXPECT_FALSE(find_unique({}, kPattern));
  EXPECT_FALSE(find_unique(other, {}));
}

// A first byte that repeats before the match must not hide it.
TEST(FindUnique, FindsAMatchOverlappingAFalseStart) {
  const std::vector<unsigned char> code = {0x55, 0x55, 0x48, 9, 9, 0xc3};
  EXPECT_EQ(find_unique(code, kPattern), 1U);
}

}  // namespace
}  // namespace nightcap::run
