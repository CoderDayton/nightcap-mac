// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <vector>

#include "appkit/anti_afk/anti_afk.h"
#include "nightcap/platform/mac_keys.h"

namespace nightcap::darwin::appkit {
namespace {

constexpr std::uint64_t kQuiet = AntiAfk::kQuietNs;

platform::PlatformEvent At(std::uint64_t ns, platform::PlatformEventPayload payload) {
    return {ns, 1, std::move(payload)};
}

TEST(AntiAfkTest, TapsScrollLockOnceEveryQuietSpell) {
    AntiAfk anti_afk;
    std::vector<RawEvent> out;
    EXPECT_FALSE(anti_afk.Tap(kQuiet - 1, 3, out));
    EXPECT_TRUE(out.empty());

    ASSERT_TRUE(anti_afk.Tap(kQuiet, 3, out));
    ASSERT_EQ(out.size(), 2U);
    EXPECT_EQ(out[0].kind, EventKind::kKeyDown);
    EXPECT_EQ(out[1].kind, EventKind::kKeyUp);
    for (const RawEvent& key : out) {
        EXPECT_EQ(key.window, 3);
        // The client drops a key it has no code for.
        EXPECT_NE(key.key, platform::kNoMacKey);
        EXPECT_EQ(key.key, 107U);
        EXPECT_EQ(key.modifiers, 0U);
        EXPECT_TRUE(key.text.empty());
    }

    EXPECT_FALSE(anti_afk.Tap(kQuiet + 1, 3, out));
    EXPECT_TRUE(anti_afk.Tap(2 * kQuiet, 3, out));
}

TEST(AntiAfkTest, DeliberateInputRestartsTheWait) {
    const platform::PlatformEventPayload inputs[] = {
        platform::KeyEvent{.pressed = true},         platform::MouseButtonEvent{.pressed = true},
        platform::MouseWheelEvent{.delta_y = 1.0F},  platform::GamepadButtonEvent{.pressed = true},
        platform::GamepadAxisEvent{.value = -20000},
    };
    for (const platform::PlatformEventPayload& input : inputs) {
        AntiAfk anti_afk;
        std::vector<RawEvent> out;
        anti_afk.Saw(At(1000, input));
        EXPECT_FALSE(anti_afk.Tap(kQuiet + 999, 1, out)) << input.index();
        EXPECT_TRUE(anti_afk.Tap(kQuiet + 1000, 1, out)) << input.index();
    }
}

TEST(AntiAfkTest, DriftAndAPassingPointerDoNot) {
    AntiAfk anti_afk;
    std::vector<RawEvent> out;
    anti_afk.Saw(At(1000, platform::GamepadAxisEvent{.value = 3000}));
    anti_afk.Saw(At(1000, platform::MouseMotionEvent{.delta_x = 5.0F}));
    anti_afk.Saw(At(1000, platform::KeyEvent{.pressed = false}));
    anti_afk.Saw(At(1000, platform::WindowFocusEvent{}));
    EXPECT_TRUE(anti_afk.Tap(kQuiet, 1, out));
}

}
}
