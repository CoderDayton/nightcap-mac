// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <stdlib.h>

#include <algorithm>

#include <gtest/gtest.h>

#include "launch/client_flags.h"
#include "nightcap/darwin/forcefeedback.h"
#include "nightcap/graphics/vulkan_gpus.h"

namespace nightcap::run {
namespace {

// A machine with no Vulkan driver at all, as one whose GPU lacks Vulkan 1.3 looks once llvmpipe is set aside.
class RendererFallbackTest : public ::testing::Test {
protected:
    void SetUp() override {
        ::unsetenv("NIGHTCAP_METAL");
        ::setenv("VK_DRIVER_FILES", "/nonexistent/nightcap-no-driver.json", 1);
        if (!darwin::metal_offered()) GTEST_SKIP() << "built without Metal";
    }
    void TearDown() override {
        ::unsetenv("NIGHTCAP_METAL");
        ::unsetenv("VK_DRIVER_FILES");
    }
    runtime::ProcessEnvironment environment_;
};

TEST_F(RendererFallbackTest, AutomaticDrawsWithOpenGlWithoutAGpu) {
    fall_back_to_opengl(environment_);
    ASSERT_NE(::getenv("NIGHTCAP_METAL"), nullptr);
    EXPECT_STREQ(::getenv("NIGHTCAP_METAL"), "0");
    EXPECT_FALSE(darwin::metal_offered());
}

TEST_F(RendererFallbackTest, AGpuKeepsMetal) {
    ::unsetenv("VK_DRIVER_FILES");
    const auto gpus = graphics::ListGpus();
    if (!gpus || std::ranges::none_of(*gpus, [](const graphics::DeviceCandidate& gpu) {
            return gpu.usable && gpu.type != VK_PHYSICAL_DEVICE_TYPE_CPU;
        })) {
        GTEST_SKIP() << "no GPU with Vulkan 1.3 here";
    }
    fall_back_to_opengl(environment_);
    EXPECT_EQ(::getenv("NIGHTCAP_METAL"), nullptr);
}

TEST_F(RendererFallbackTest, AChosenRendererStays) {
    ::setenv("NIGHTCAP_METAL", "1", 1);
    fall_back_to_opengl(environment_);
    EXPECT_STREQ(::getenv("NIGHTCAP_METAL"), "1");
}

}
}
