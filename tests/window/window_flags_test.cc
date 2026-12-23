// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/window_flags.h"

#include <gtest/gtest.h>

namespace nightcap::window {
namespace {

TEST(WindowFlagsTest, HighDensityFollowsTheLookOnEverySurface) {
    for (const Surface surface : {Surface::kNone, Surface::kOpenGl, Surface::kVulkan}) {
        WindowLook look{.surface = surface, .resizable = true};
        const SDL_WindowFlags low = WindowFlagsFor(look);
        EXPECT_EQ(low & SDL_WINDOW_HIGH_PIXEL_DENSITY, 0U);
        look.high_density = true;
        const SDL_WindowFlags high = WindowFlagsFor(look);
        EXPECT_EQ(high, low | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    }
}

TEST(WindowFlagsTest, WindowsStartHiddenWithTheirSurface) {
    EXPECT_EQ(WindowFlagsFor(WindowLook{.surface = Surface::kNone}), SDL_WINDOW_HIDDEN);
    EXPECT_EQ(WindowFlagsFor(WindowLook{.surface = Surface::kOpenGl}), SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
    EXPECT_EQ(WindowFlagsFor(WindowLook{.surface = Surface::kVulkan}), SDL_WINDOW_HIDDEN | SDL_WINDOW_VULKAN);
}

TEST(WindowFlagsTest, TheGameWindowIsAlwaysResizableAndNeverBorderless) {
    const SDL_WindowFlags game =
        WindowFlagsFor(WindowLook{.surface = Surface::kNone, .game = true, .borderless = true, .fullscreen = true});
    EXPECT_EQ(game, SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_FULLSCREEN);
    const SDL_WindowFlags popup = WindowFlagsFor(WindowLook{.surface = Surface::kNone, .borderless = true});
    EXPECT_EQ(popup, SDL_WINDOW_HIDDEN | SDL_WINDOW_BORDERLESS);
}

TEST(WindowFlagsTest, PopupsLeaveTheKeyboardWithTheirWindowAndCanBeSeenThrough) {
    WindowLook look{.surface = Surface::kVulkan, .resizable = true, .borderless = true, .popup = Popup::kMenu};
    const SDL_WindowFlags common =
        SDL_WINDOW_HIDDEN | SDL_WINDOW_VULKAN | SDL_WINDOW_NOT_FOCUSABLE | SDL_WINDOW_TRANSPARENT;
    EXPECT_EQ(WindowFlagsFor(look), common | SDL_WINDOW_POPUP_MENU);
    look.popup = Popup::kTooltip;
    EXPECT_EQ(WindowFlagsFor(look), common | SDL_WINDOW_TOOLTIP);
}

}
}
