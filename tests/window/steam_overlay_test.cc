// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/steam_overlay.h"

#include <gtest/gtest.h>

namespace nightcap::window {
namespace {

using Kind = SteamInput::Kind;

TEST(SteamOverlayInput, ShiftTabBecomesAnX11KeyPressWithShiftHeld) {
    SDL_Event event{};
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.down = true;
    event.key.raw = 15;  // evdev KEY_TAB
    event.key.mod = SDL_KMOD_LSHIFT;
    event.common.timestamp = 5'000'000'000;
    SteamPointer pointer;
    const SteamInputBatch batch = ToSteamInput(event, 1.0F, pointer);
    ASSERT_EQ(batch.count, 1U);
    EXPECT_EQ(batch.events[0].kind, Kind::kKeyPress);
    EXPECT_EQ(batch.events[0].detail, 23U);
    EXPECT_EQ(batch.events[0].state, 1U);  // ShiftMask
    EXPECT_EQ(batch.events[0].time_ms, 5000U);
}

TEST(SteamOverlayInput, KeysWithoutAHardwareCodeAreSkipped) {
    SDL_Event event{};
    event.type = SDL_EVENT_KEY_UP;
    SteamPointer pointer;
    EXPECT_EQ(ToSteamInput(event, 1.0F, pointer).count, 0U);
}

TEST(SteamOverlayInput, PointerMovesInWindowPixels) {
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.x = 100.25F;
    event.motion.y = 40.0F;
    SteamPointer pointer;
    const SteamInputBatch batch = ToSteamInput(event, 2.0F, pointer);
    ASSERT_EQ(batch.count, 1U);
    EXPECT_EQ(batch.events[0].kind, Kind::kMotion);
    EXPECT_EQ(batch.events[0].x, 201);
    EXPECT_EQ(batch.events[0].y, 80);
}

TEST(SteamOverlayInput, ButtonMaskFollowsPressAndRelease) {
    SteamPointer pointer;
    SDL_Event press{};
    press.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    press.button.down = true;
    press.button.button = SDL_BUTTON_RIGHT;
    SteamInputBatch batch = ToSteamInput(press, 1.0F, pointer);
    ASSERT_EQ(batch.count, 1U);
    EXPECT_EQ(batch.events[0].detail, 3U);
    EXPECT_EQ(batch.events[0].state, 0U);
    EXPECT_EQ(pointer.buttons, 1U << 10);  // Button3Mask

    SDL_Event release = press;
    release.type = SDL_EVENT_MOUSE_BUTTON_UP;
    release.button.down = false;
    batch = ToSteamInput(release, 1.0F, pointer);
    ASSERT_EQ(batch.count, 1U);
    EXPECT_EQ(batch.events[0].kind, Kind::kButtonRelease);
    EXPECT_EQ(batch.events[0].state, 1U << 10);
    EXPECT_EQ(pointer.buttons, 0U);
}

TEST(SteamOverlayInput, WheelTicksBecomeButtonClicksCappedPerEvent) {
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_WHEEL;
    event.wheel.integer_y = -5;
    event.wheel.integer_x = 1;
    SteamPointer pointer;
    const SteamInputBatch batch = ToSteamInput(event, 1.0F, pointer);
    ASSERT_EQ(batch.count, 6U);
    EXPECT_EQ(batch.events[0].kind, Kind::kButtonPress);
    EXPECT_EQ(batch.events[0].detail, 5U);
    EXPECT_EQ(batch.events[1].kind, Kind::kButtonRelease);
    EXPECT_EQ(batch.events[3].detail, 5U);
    EXPECT_EQ(batch.events[4].detail, 7U);
}

}
}
