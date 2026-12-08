// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_TESTS_METAL_COMMAND_FIXTURE_H_
#define NIGHTCAP_TESTS_METAL_COMMAND_FIXTURE_H_

#include <array>
#include <cstdlib>
#include <memory>
#include <utility>

#include "device_fixture.h"
#include "nightcap/metal/command.h"

namespace nightcap::metal {

inline constexpr std::uint64_t kRGBA8Unorm = 70;
inline constexpr std::uint64_t kDepth32Float = 252;

class MetalCommandTest : public MetalDeviceTest {
protected:
    void SetUp() override {
        MetalDeviceTest::SetUp();
        if (IsSkipped() || HasFatalFailure()) return;
        auto queue = CommandQueue::Create(device_, EncodesOnWorker());
        ASSERT_TRUE(queue) << queue.error().message;
        queue_ = *queue;
    }
    void TearDown() override {
        queue_.reset();
        MetalDeviceTest::TearDown();
    }

    virtual bool EncodesOnWorker() const { return std::getenv("NIGHTCAP_TEST_ENCODE_THREAD") != nullptr; }

    std::unique_ptr<CommandBuffer> NewBuffer() {
        auto buffer = queue_->MakeCommandBuffer();
        EXPECT_TRUE(buffer) << (buffer ? "" : buffer.error().message);
        return buffer ? std::move(*buffer) : nullptr;
    }

    std::shared_ptr<Texture> Target(std::uint64_t format, std::uint32_t size, std::uint32_t samples = 1) {
        TextureDescriptor descriptor;
        descriptor.type = samples > 1 ? TextureType::k2DMultisample : TextureType::k2D;
        descriptor.pixel_format = format;
        descriptor.width = descriptor.height = size;
        descriptor.sample_count = samples;
        descriptor.usage = kTextureUsageShaderRead | kTextureUsageRenderTarget;
        auto texture = Texture::Create(device_, descriptor);
        EXPECT_TRUE(texture) << (texture ? "" : texture.error().message);
        return texture ? std::shared_ptr<Texture>(std::move(*texture)) : nullptr;
    }

    std::shared_ptr<Buffer> Shared(std::uint64_t length) {
        auto buffer = Buffer::Create(device_, length, StorageMode::kShared);
        EXPECT_TRUE(buffer) << (buffer ? "" : buffer.error().message);
        return buffer ? std::shared_ptr<Buffer>(std::move(*buffer)) : nullptr;
    }

    static RenderPass ClearPass(std::shared_ptr<Texture> texture, std::array<double, 4> colour) {
        RenderPass pass;
        pass.colors[0].texture = std::move(texture);
        pass.colors[0].load = LoadAction::kClear;
        pass.colors[0].store = StoreAction::kStore;
        pass.colors[0].clear = colour;
        return pass;
    }

    static TextureRegion Whole(std::uint32_t size) { return {0, 0, {0, 0, 0}, {size, size, 1}}; }

    static void Run(CommandBuffer& buffer) {
        const Result<void> committed = buffer.Commit();
        ASSERT_TRUE(committed) << committed.error().message;
        buffer.WaitUntilCompleted();
        EXPECT_EQ(buffer.status(), CommandStatus::kCompleted);
    }

    std::shared_ptr<CommandQueue> queue_;
};

}

#endif
