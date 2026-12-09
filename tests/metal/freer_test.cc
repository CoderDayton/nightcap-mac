// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <atomic>
#include <thread>
#include <vector>

#include "metal/freer.h"

namespace nightcap::metal {
namespace {

// The client's thread hands frees over and goes on; it never runs them.
TEST(FreerTest, RunsFreesOffTheCallingThread) {
    Freer freer;
    std::thread::id ran_on;
    freer.Push([&] { ran_on = std::this_thread::get_id(); });
    freer.Stop();
    EXPECT_NE(ran_on, std::thread::id{});
    EXPECT_NE(ran_on, std::this_thread::get_id());
}

// What the device owns goes after Stop, so nothing queued may be left behind.
TEST(FreerTest, StopRunsEverythingQueuedInOrder) {
    Freer freer;
    std::vector<int> order;
    for (int i = 0; i < 100; ++i) freer.Push([&order, i] { order.push_back(i); });
    freer.Stop();
    ASSERT_EQ(order.size(), 100U);
    for (int i = 0; i < 100; ++i) EXPECT_EQ(order[static_cast<std::size_t>(i)], i);
}

// Objects the device frees while it goes are freed at once.
TEST(FreerTest, RunsInlineOnceStopped) {
    Freer freer;
    freer.Stop();
    std::thread::id ran_on;
    freer.Push([&] { ran_on = std::this_thread::get_id(); });
    EXPECT_EQ(ran_on, std::this_thread::get_id());
}

}
}
