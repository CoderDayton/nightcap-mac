// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <csignal>
#include <cstdlib>

#include "nightcap/settings/sdl_audio_devices.h"

namespace nightcap::ui {
namespace {

TEST(SignalsTest, ListingAudioDevicesLeavesTerminateAndInterruptAlone) {
    ::setenv("SDL_AUDIODRIVER", "dummy", 1);
    const auto source = settings::MakeSdlAudioDeviceSource();
    (void)source->Names(settings::DeviceKind::kOutput);
    for (const int number : {SIGTERM, SIGINT}) {
        struct sigaction current{};
        ASSERT_EQ(::sigaction(number, nullptr, &current), 0);
        EXPECT_EQ(current.sa_handler, SIG_DFL) << number;
    }
}

}
}
