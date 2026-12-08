// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <cstring>
#include <fstream>

#include "command_fixture.h"

namespace nightcap::metal {
namespace {

constexpr std::uint64_t kLarge = std::uint64_t{8} << 20;

std::uint64_t ResidentBytes() {
    std::ifstream statm("/proc/self/statm");
    std::uint64_t size = 0, resident = 0;
    statm >> size >> resident;
    return resident * 4096;
}

// Large shared buffers are what the client stages uploads in, mostly unwritten.
class MetalLargeBufferTest : public MetalCommandTest {
protected:
    void SetUp() override {
        MetalCommandTest::SetUp();
        if (IsSkipped() || HasFatalFailure()) return;
        if (!device_->host_backed()) GTEST_SKIP() << "the driver cannot import host memory";
    }

    std::shared_ptr<Texture> Cleared(std::uint32_t size, std::array<double, 4> colour) {
        auto texture = Target(kRGBA8Unorm, size);
        auto buffer = NewBuffer();
        if (texture == nullptr || buffer == nullptr) return nullptr;
        EXPECT_TRUE(buffer->BeginRenderPass(ClearPass(texture, colour)));
        buffer->EndRenderPass();
        Run(*buffer);
        return texture;
    }

    // An upload reads what the buffer holds when the commands are committed,
    // including bytes written after the copy was encoded.
    void UploadsWhatWasWrittenBeforeCommit() {
        auto large = Shared(kLarge);
        auto texture = Cleared(8, {0, 0, 0, 0});
        auto pixels = Shared(8 * 8 * 4);
        ASSERT_TRUE(large && texture && pixels);
        const std::uint64_t at = (5 << 20) + 256;
        auto* in = static_cast<std::uint8_t*>(large->contents()) + at;

        auto buffer = NewBuffer();
        ASSERT_TRUE(buffer);
        ASSERT_TRUE(buffer->CopyBufferToTexture(large, at, 8 * 4, texture, Whole(8)));
        ASSERT_TRUE(buffer->CopyTextureToBuffer(texture, Whole(8), pixels, 0, 0));
        for (std::size_t i = 0; i < 8 * 8 * 4; ++i) in[i] = static_cast<std::uint8_t>(i * 7 + 3);
        Run(*buffer);

        EXPECT_EQ(std::memcmp(pixels->contents(), in, 8 * 8 * 4), 0);
    }

    // Once the GPU uses the buffer, CPU and GPU share its memory both ways.
    void SharesItsMemoryWithTheGpuOnceUsed() {
        auto large = Shared(kLarge);
        auto small = Shared(16);
        ASSERT_TRUE(large && small);
        auto* bytes = static_cast<std::uint8_t*>(large->contents());
        const std::uint64_t at = (3 << 20) + 64;
        for (std::uint8_t i = 0; i < 16; ++i) bytes[at + i] = static_cast<std::uint8_t>(i + 1);

        auto first = NewBuffer();
        ASSERT_TRUE(first);
        ASSERT_TRUE(first->CopyBufferToBuffer(large, at, small, 0, 16));
        Run(*first);
        EXPECT_EQ(std::memcmp(small->contents(), bytes + at, 16), 0);
        EXPECT_EQ(large->contents(), bytes);

        for (std::uint8_t i = 0; i < 16; ++i) bytes[at + i] = static_cast<std::uint8_t>(200 + i);
        auto second = NewBuffer();
        ASSERT_TRUE(second);
        ASSERT_TRUE(second->CopyBufferToBuffer(large, at, small, 0, 16));
        Run(*second);
        EXPECT_EQ(std::memcmp(small->contents(), bytes + at, 16), 0);

        auto red = Cleared(4, {1, 0, 0, 1});
        ASSERT_TRUE(red);
        auto third = NewBuffer();
        ASSERT_TRUE(third);
        ASSERT_TRUE(third->CopyTextureToBuffer(red, Whole(4), large, 6 << 20, 0));
        Run(*third);
        const std::uint8_t* written = bytes + (6 << 20);
        EXPECT_EQ(written[0], 255);
        EXPECT_EQ(written[1], 0);
        EXPECT_EQ(written[4 * 4 * 4 - 1], 255);
    }

    // What the GPU wrote into the buffer is what a later upload from it reads.
    void UploadsWhatTheGpuWroteBeforeIt() {
        auto large = Shared(kLarge);
        auto green = Cleared(4, {0, 1, 0, 1});
        auto target = Cleared(4, {0, 0, 0, 0});
        auto pixels = Shared(4 * 4 * 4);
        ASSERT_TRUE(large && green && target && pixels);

        auto buffer = NewBuffer();
        ASSERT_TRUE(buffer);
        ASSERT_TRUE(buffer->CopyTextureToBuffer(green, Whole(4), large, 1 << 20, 0));
        ASSERT_TRUE(buffer->CopyBufferToTexture(large, 1 << 20, 0, target, Whole(4)));
        ASSERT_TRUE(buffer->CopyTextureToBuffer(target, Whole(4), pixels, 0, 0));
        Run(*buffer);

        const auto* out = static_cast<const std::uint8_t*>(pixels->contents());
        EXPECT_EQ(out[0], 0);
        EXPECT_EQ(out[1], 255);
        EXPECT_EQ(out[3], 255);
    }
};

class MetalWorkerLargeBufferTest : public MetalLargeBufferTest {
protected:
    bool EncodesOnWorker() const override { return true; }
};

TEST_F(MetalLargeBufferTest, CostsOnlyThePagesWrittenAndStartsZeroed) {
    const std::uint64_t before = ResidentBytes();
    std::vector<std::shared_ptr<Buffer>> held;
    for (int i = 0; i < 32; ++i) {
        held.push_back(Shared(kLarge));
        ASSERT_TRUE(held.back());
        auto* bytes = static_cast<std::uint8_t*>(held.back()->contents());
        EXPECT_EQ(bytes[0], 0);
        EXPECT_EQ(bytes[kLarge - 1], 0);
        std::memset(bytes + (1 << 20), 0xAB, 4096);
    }
    // 256 MiB of buffers with one page of each written.
    EXPECT_LT(ResidentBytes() - before, std::uint64_t{32} << 20);
}

// The client stages 256 KiB-1 MiB uploads in shared buffers and blits them
// into private ones. The staging buffer gives the bytes and stays off the GPU.
TEST_F(MetalLargeBufferTest, BlitsAStagedBufferWithoutTakingItOntoTheGpu) {
    constexpr std::uint64_t kStaged = 576 << 10;
    auto staged = Shared(kStaged);
    auto gpu = Buffer::Create(device_, kStaged, StorageMode::kPrivate);
    auto back = Shared(64);
    ASSERT_TRUE(staged && gpu && back);
    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer);
    ASSERT_TRUE(buffer->CopyBufferToBuffer(staged, 300 << 10, *gpu, 1024, 64));
    auto* in = static_cast<std::uint8_t*>(staged->contents()) + (300 << 10);
    for (std::uint8_t i = 0; i < 64; ++i) in[i] = static_cast<std::uint8_t>(i * 3 + 1);
    Run(*buffer);
    auto readback = NewBuffer();
    ASSERT_TRUE(readback);
    ASSERT_TRUE(readback->CopyBufferToBuffer(*gpu, 1024, back, 0, 64));
    Run(*readback);
    EXPECT_EQ(std::memcmp(back->contents(), in, 64), 0);
    EXPECT_FALSE(staged->on_gpu());
}

TEST_F(MetalLargeBufferTest, UploadsWhatWasWrittenBeforeCommit) { UploadsWhatWasWrittenBeforeCommit(); }
TEST_F(MetalWorkerLargeBufferTest, UploadsWhatWasWrittenBeforeCommit) { UploadsWhatWasWrittenBeforeCommit(); }
TEST_F(MetalLargeBufferTest, SharesItsMemoryWithTheGpuOnceUsed) { SharesItsMemoryWithTheGpuOnceUsed(); }
TEST_F(MetalWorkerLargeBufferTest, SharesItsMemoryWithTheGpuOnceUsed) { SharesItsMemoryWithTheGpuOnceUsed(); }
TEST_F(MetalLargeBufferTest, UploadsWhatTheGpuWroteBeforeIt) { UploadsWhatTheGpuWroteBeforeIt(); }
TEST_F(MetalWorkerLargeBufferTest, UploadsWhatTheGpuWroteBeforeIt) { UploadsWhatTheGpuWroteBeforeIt(); }

}
}
