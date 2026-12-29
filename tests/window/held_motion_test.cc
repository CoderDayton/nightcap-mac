// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/held_motion.h"

#include <gtest/gtest.h>

namespace nightcap::window {
namespace {

constexpr WindowPoint kPinned{500, 400};
constexpr WindowPoint kNone{};

TEST(HeldMotion, PositionsMoveACameraWithoutRelativeMotion) {
    HeldMotion held;
    held.Begin();
    EXPECT_FALSE(held.Take({504, 402}, kNone, kPinned));
    const auto moved = held.Take({510, 399}, kNone, kPinned);
    ASSERT_TRUE(moved);
    EXPECT_EQ(moved->x, 6);
    EXPECT_EQ(moved->y, -3);
}

TEST(HeldMotion, TheWarpBackIsNotMotion) {
    HeldMotion held;
    held.Begin();
    held.Take({504, 400}, kNone, kPinned);
    EXPECT_FALSE(held.Take(kPinned, kNone, kPinned));
    const auto moved = held.Take({508, 400}, kNone, kPinned);
    ASSERT_TRUE(moved);
    EXPECT_EQ(moved->x, 4);
}

TEST(HeldMotion, ANewHoldDoesNotJumpToThePointer) {
    HeldMotion held;
    held.Begin();
    held.Take({504, 400}, kNone, kPinned);
    held.Take({900, 400}, kNone, kPinned);
    held.Begin();
    EXPECT_FALSE(held.Take({200, 100}, kNone, kPinned));
}

TEST(HeldMotion, RelativeMotionIsNotCountedTwice) {
    HeldMotion held;
    held.Begin();
    held.Take({504, 402}, kNone, kPinned);
    const auto moved = held.Take({507, 404}, {3, 2}, kPinned);
    ASSERT_TRUE(moved);
    EXPECT_EQ(moved->x, 3);
    EXPECT_FALSE(held.Take({510, 406}, kNone, kPinned));
    held.Begin();
    EXPECT_FALSE(held.Take({520, 406}, kNone, kPinned));
    EXPECT_FALSE(held.Take({530, 406}, kNone, kPinned));
}

}
}
