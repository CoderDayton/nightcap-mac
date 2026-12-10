// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_TESTS_METAL_DEVICE_FIXTURE_H_
#define NIGHTCAP_TESTS_METAL_DEVICE_FIXTURE_H_

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <cstdlib>
#include <memory>

#include "nightcap/metal/device.h"

namespace nightcap::metal {

// Needs the GPU, so it runs only with NIGHTCAP_SDL_TEST=1. A test that opens no window uses SDL's offscreen
// driver and needs no display; SDL_VIDEO_DRIVER still picks another.
class MetalDeviceTest : public ::testing::Test {
protected:
    void SetUp() override {
        if (std::getenv("NIGHTCAP_SDL_TEST") == nullptr) GTEST_SKIP() << "set NIGHTCAP_SDL_TEST=1 to use the GPU";
        if (OpensWindows()) {
            SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
        } else {
            SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
        }
        ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO)) << SDL_GetError();
        sdl_ = true;
        auto device = Device::Create();
        ASSERT_TRUE(device) << device.error().message;
        device_ = *device;
    }
    void TearDown() override {
        device_.reset();
        if (sdl_) SDL_Quit();
    }

    virtual bool OpensWindows() const { return false; }

    std::shared_ptr<Device> device_;
    bool sdl_ = false;
};

}

#endif
