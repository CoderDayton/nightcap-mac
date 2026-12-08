// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/core_pinning.h"

#include <gtest/gtest.h>

#include <thread>

namespace nightcap::darwin {
namespace {

TEST(ParseCpuList, ReadsRangesAndSingles) {
    const auto set = ParseCpuList("0-3,8,10-11\n");
    ASSERT_TRUE(set);
    EXPECT_EQ(CPU_COUNT(&*set), 7);
    EXPECT_TRUE(CPU_ISSET(3, &*set));
    EXPECT_TRUE(CPU_ISSET(8, &*set));
    EXPECT_FALSE(CPU_ISSET(9, &*set));
    EXPECT_TRUE(CPU_ISSET(11, &*set));
}

TEST(ParseCpuList, RejectsEmptyAndMalformedLists) {
    EXPECT_FALSE(ParseCpuList(""));
    EXPECT_FALSE(ParseCpuList("\n"));
    EXPECT_FALSE(ParseCpuList("a-3"));
    EXPECT_FALSE(ParseCpuList("5-2"));
    EXPECT_FALSE(ParseCpuList("1-2x"));
}

TEST(CorePinning, QosNarrowsOnlyWithinTheThreadsCoresAndChildrenGetThemBack) {
    if (!CorePinningEnabled()) GTEST_SKIP() << "no performance and efficiency cores";
    std::thread([] {
        cpu_set_t start;
        ASSERT_EQ(sched_getaffinity(0, sizeof start, &start), 0);
        EXPECT_FALSE(UnpinnedAffinity());

        PinForQos(0x09);
        cpu_set_t pinned;
        ASSERT_EQ(sched_getaffinity(0, sizeof pinned, &pinned), 0);
        cpu_set_t outside;
        CPU_XOR(&outside, &pinned, &start);
        CPU_AND(&outside, &outside, &pinned);
        EXPECT_EQ(CPU_COUNT(&outside), 0);
        const auto unpinned = UnpinnedAffinity();
        ASSERT_TRUE(unpinned);
        EXPECT_TRUE(CPU_EQUAL(&*unpinned, &start));

        PinForQos(0x21);
        const auto still_unpinned = UnpinnedAffinity();
        ASSERT_TRUE(still_unpinned);
        EXPECT_TRUE(CPU_EQUAL(&*still_unpinned, &start));

        PinForQos(0x15);
        cpu_set_t restored;
        ASSERT_EQ(sched_getaffinity(0, sizeof restored, &restored), 0);
        EXPECT_TRUE(CPU_EQUAL(&restored, &start));
        EXPECT_FALSE(UnpinnedAffinity());
    }).join();
}

}
}
