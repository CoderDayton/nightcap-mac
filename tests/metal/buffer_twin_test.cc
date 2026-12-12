// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <chrono>
#include <cstring>
#include <thread>
#include <vector>

#include "command_fixture.h"
#include "metal/ao_scale.h"
#include "metal/bindings.h"
#include "metal/buffer_twin.h"
#include "metal/cloud_scale.h"
#include "metal/viewport_scale.h"

namespace nightcap::metal {
namespace {

using namespace std::chrono_literals;

std::vector<TwinSpan> Spans(std::initializer_list<std::pair<std::uint64_t, std::uint64_t>> writes) {
    ChangedSpans changed;
    for (const auto& [begin, end] : writes) changed.Add(begin, end);
    return changed.Take();
}

TEST(ChangedSpansTest, ARingsWritesInARowBecomeOneSpan) {
    EXPECT_EQ(Spans({{0, 256}, {256, 512}, {512, 768}}), (std::vector<TwinSpan>{{0, 768}}));
}

TEST(ChangedSpansTest, SpansApartStayApartAndOverlapsJoin) {
    EXPECT_EQ(Spans({{1024, 2048}, {0, 256}, {1536, 3000}}), (std::vector<TwinSpan>{{1024, 3000}, {0, 256}}));
}

TEST(ChangedSpansTest, OneSpanTooManyJoinsOnlyTheNearestTwo) {
    ChangedSpans changed;
    // Every gap is 990 bytes but the one between 7000 and 7020.
    for (std::uint64_t i = 0; i < ChangedSpans::kMost; ++i) changed.Add(i * 1000, i * 1000 + 10);
    changed.Add(7020, 7030);
    const std::vector<TwinSpan> spans = changed.Take();
    ASSERT_EQ(spans.size(), ChangedSpans::kMost);
    std::uint64_t copied = 0;
    for (const TwinSpan& span : spans) copied += span.end - span.begin;
    EXPECT_EQ(copied, ChangedSpans::kMost * 10 + 10 + 10);
    EXPECT_NE(std::ranges::find(spans, TwinSpan{7000, 7030}), spans.end());
}

TEST(ChangedSpansTest, TakingEmptiesIt) {
    ChangedSpans changed;
    changed.Add(0, 16);
    EXPECT_FALSE(changed.Take().empty());
    EXPECT_TRUE(changed.Take().empty());
}

class BufferTwinTest : public MetalCommandTest {
protected:
    void SetUp() override {
        MetalCommandTest::SetUp();
        if (IsSkipped() || HasFatalFailure()) return;
        // A GPU that shares memory with the CPU makes no twins of its own.
        device_->twins().SetBudget(std::uint64_t{64} << 20);
    }

    std::shared_ptr<Buffer> Managed(std::uint64_t length) {
        auto buffer = Buffer::Create(device_, length, StorageMode::kManaged);
        EXPECT_TRUE(buffer) << (buffer ? "" : buffer.error().message);
        return buffer ? std::shared_ptr<Buffer>(std::move(*buffer)) : nullptr;
    }

    static void Write(const Buffer& buffer, std::uint64_t offset, std::uint8_t value, std::uint64_t bytes) {
        std::memset(static_cast<std::byte*>(buffer.contents()) + offset, value, bytes);
    }

    // What the GPU sees of `from` at `offset`, read through a copy into a shared buffer.
    std::vector<std::uint8_t> GpuReads(const std::shared_ptr<Buffer>& from, std::uint64_t offset, std::uint64_t bytes) {
        auto into = Shared(bytes);
        auto commands = NewBuffer();
        EXPECT_TRUE(into && commands);
        if (!into || !commands) return {};
        const Result<void> copied = commands->CopyBufferToBuffer(from, offset, into, 0, bytes);
        EXPECT_TRUE(copied) << (copied ? "" : copied.error().message);
        Run(*commands);
        const auto* begin = static_cast<const std::uint8_t*>(into->contents());
        return {begin, begin + bytes};
    }

    static std::vector<std::uint8_t> Filled(std::uint8_t value, std::uint64_t bytes) {
        return std::vector(bytes, value);
    }
};

TEST_F(BufferTwinTest, TheGpuReadsAManagedBufferFromItsTwin) {
    auto managed = Managed(64 << 10);
    ASSERT_TRUE(managed);
    Write(*managed, 0, 0xA1, 256);
    EXPECT_EQ(GpuReads(managed, 0, 256), Filled(0xA1, 256));
    EXPECT_NE(managed->handle(), managed->host_handle());
}

TEST_F(BufferTwinTest, AMarkedWriteReachesTheTwinBeforeTheNextCommands) {
    auto managed = Managed(64 << 10);
    ASSERT_TRUE(managed);
    EXPECT_EQ(GpuReads(managed, 0, 256), Filled(0, 256));
    Write(*managed, 256, 0xB2, 256);
    managed->Modified(256, 256);
    EXPECT_EQ(GpuReads(managed, 256, 256), Filled(0xB2, 256));
}

// Roblox's constants are in managed buffers; a write the client never marked stays off the GPU.
TEST_F(BufferTwinTest, RenderScaleChangesToConstantsReachTheTwin) {
    auto managed = Managed(64 << 10);
    ASSERT_TRUE(managed);
    StageBindings stage;
    stage.buffers[0] = {managed, 1024};
    stage.buffers[4] = {managed, 4096};
    const float viewport[2] = {1.0F / 3440, 1.0F / 1360};
    const float clouds[2] = {2.0F / 3440, 2.0F / 1360};
    auto* const contents = static_cast<std::byte*>(managed->contents());
    std::memcpy(contents + 1024 + kInvViewportAt, viewport, sizeof viewport);
    std::memcpy(contents + 4096, clouds, sizeof clouds);
    managed->Modified(0, 8192);
    const auto gpu_float = [&](std::uint64_t offset) {
        const std::vector<std::uint8_t> bytes = GpuReads(managed, offset, sizeof(float));
        float value = 0.0F;
        if (bytes.size() == sizeof value) std::memcpy(&value, bytes.data(), sizeof value);
        return value;
    };
    ASSERT_FLOAT_EQ(gpu_float(4096), clouds[0]);

    ASSERT_NE(ScaleViewportSize(stage, 0, {3440, 1360}, {2305, 911}), nullptr);
    ScaleCloudSize(stage, 4, {3440, 1360}, {2305, 911});
    EXPECT_FLOAT_EQ(gpu_float(1024 + kInvViewportAt), 1.0F / 2305);
    EXPECT_FLOAT_EQ(gpu_float(1024 + kInvViewportAt + 4), 1.0F / 911);
    EXPECT_FLOAT_EQ(gpu_float(4096), 2.0F / 2305);
    EXPECT_FLOAT_EQ(gpu_float(4100), 2.0F / 911);
}

// Below 100% the AO image is made smaller, and the shader's positions must cover it, not its top-left part.
TEST_F(BufferTwinTest, TheAoUpsamplersPositionsCoverItsScaledImage) {
    auto managed = Managed(64 << 10);
    ASSERT_TRUE(managed);
    StageBindings kernel;
    kernel.buffers[1] = {managed, 2048};
    const float params[4] = {1.0F / 3440, 1.0F / 1360, 1.0F / 3440, 1.0F / 1360};
    std::memcpy(static_cast<std::byte*>(managed->contents()) + 2048 + kSsaoParamsAt, params, sizeof params);
    managed->Modified(0, 8192);
    const auto gpu_float = [&](std::uint64_t offset) {
        const std::vector<std::uint8_t> bytes = GpuReads(managed, offset, sizeof(float));
        float value = 0.0F;
        if (bytes.size() == sizeof value) std::memcpy(&value, bytes.data(), sizeof value);
        return value;
    };
    // Twice: the same constants dispatched again are not scaled again.
    ScaleAoSize(kernel, 1, {3440, 1360}, {2305, 911});
    ScaleAoSize(kernel, 1, {3440, 1360}, {2305, 911});
    const std::uint64_t at = 2048 + kSsaoParamsAt;
    EXPECT_FLOAT_EQ(gpu_float(at), 1.0F / 2305);
    EXPECT_FLOAT_EQ(gpu_float(at + 4), 1.0F / 911);
    EXPECT_FLOAT_EQ(gpu_float(at + 8), 1.0F / 2305);
    EXPECT_FLOAT_EQ(gpu_float(at + 12), 1.0F / 911);
}

// HBAO's depth pass turns pixels into positions with the depth's size: below 100% it must be the size made.
TEST_F(BufferTwinTest, TheHbaoDepthPassReadsAllOfItsScaledDepth) {
    auto managed = Managed(64 << 10);
    ASSERT_TRUE(managed);
    StageBindings fragment;
    fragment.buffers[0] = {managed, 512};
    const float size[4] = {3440.0F, 1360.0F, 1.0F / 3440, 1.0F / 1360};
    std::memcpy(static_cast<std::byte*>(managed->contents()) + 512, size, sizeof size);
    managed->Modified(0, 8192);
    const auto gpu_float = [&](std::uint64_t offset) {
        const std::vector<std::uint8_t> bytes = GpuReads(managed, offset, sizeof(float));
        float value = 0.0F;
        if (bytes.size() == sizeof value) std::memcpy(&value, bytes.data(), sizeof value);
        return value;
    };
    ScaleAoDepthSize(fragment, 0, {3440, 1360}, {2305, 911});
    ScaleAoDepthSize(fragment, 0, {3440, 1360}, {2305, 911});
    EXPECT_FLOAT_EQ(gpu_float(512), 2305.0F);
    EXPECT_FLOAT_EQ(gpu_float(516), 911.0F);
    EXPECT_FLOAT_EQ(gpu_float(520), 1.0F / 2305);
    EXPECT_FLOAT_EQ(gpu_float(524), 1.0F / 911);
}

// Constants the client keeps in many blocks and does not rewrite every frame are fitted once, never shrunk again.
TEST_F(BufferTwinTest, HbaoSizesKeptInManyBlocksAreFittedOnce) {
    auto managed = Managed(64 << 10);
    ASSERT_TRUE(managed);
    auto* const contents = static_cast<std::byte*>(managed->contents());
    const float size[4] = {3440.0F, 1360.0F, 1.0F / 3440, 1.0F / 1360};
    constexpr int kBlocks = 6;
    for (int i = 0; i < kBlocks; ++i) std::memcpy(contents + 256 * i, size, sizeof size);
    for (int frame = 0; frame < 3; ++frame) {
        for (int i = 0; i < kBlocks; ++i) {
            StageBindings fragment;
            fragment.buffers[0] = {managed, static_cast<std::uint64_t>(256 * i)};
            ScaleAoDepthSize(fragment, 0, {3440, 1360}, {2305, 911});
        }
    }
    for (int i = 0; i < kBlocks; ++i) {
        float now[4];
        std::memcpy(now, contents + 256 * i, sizeof now);
        EXPECT_FLOAT_EQ(now[0], 2305.0F) << i;
        EXPECT_FLOAT_EQ(now[1], 911.0F) << i;
        EXPECT_FLOAT_EQ(now[2], 1.0F / 2305) << i;
    }
}

// The viewport, cloud and AO sizes the client keeps in many blocks are fitted once, never shrunk again.
TEST_F(BufferTwinTest, SizesKeptInManyBlocksAreFittedOnce) {
    auto managed = Managed(64 << 10);
    ASSERT_TRUE(managed);
    auto* const contents = static_cast<std::byte*>(managed->contents());
    constexpr std::uint64_t kBlocks = 6;
    constexpr std::uint64_t kStride = 2048;
    const float viewport[2] = {1.0F / 3440, 1.0F / 1360};
    const float clouds[2] = {2.0F / 3440, 2.0F / 1360};
    const float ssao[4] = {1.0F / 3440, 1.0F / 1360, 1.0F / 3440, 1.0F / 1360};
    for (std::uint64_t i = 0; i < kBlocks; ++i) {
        std::byte* const block = contents + kStride * i;
        std::memcpy(block + kInvViewportAt, viewport, sizeof viewport);
        std::memcpy(block + 1024, clouds, sizeof clouds);
        std::memcpy(block + 1536 + kSsaoParamsAt, ssao, sizeof ssao);
    }
    for (int frame = 0; frame < 3; ++frame) {
        for (std::uint64_t i = 0; i < kBlocks; ++i) {
            StageBindings stage;
            stage.buffers[0] = {managed, kStride * i};
            stage.buffers[4] = {managed, kStride * i + 1024};
            stage.buffers[1] = {managed, kStride * i + 1536};
            ScaleViewportSize(stage, 0, {3440, 1360}, {2305, 911});
            ScaleCloudSize(stage, 4, {3440, 1360}, {2305, 911});
            ScaleAoSize(stage, 1, {3440, 1360}, {2305, 911});
        }
    }
    const auto at = [&](std::uint64_t offset) {
        float value = 0.0F;
        std::memcpy(&value, contents + offset, sizeof value);
        return value;
    };
    for (std::uint64_t i = 0; i < kBlocks; ++i) {
        const std::uint64_t block = kStride * i;
        EXPECT_FLOAT_EQ(at(block + kInvViewportAt), 1.0F / 2305) << i;
        EXPECT_FLOAT_EQ(at(block + kInvViewportAt + 4), 1.0F / 911) << i;
        EXPECT_FLOAT_EQ(at(block + 1024), 2.0F / 2305) << i;
        EXPECT_FLOAT_EQ(at(block + 1028), 2.0F / 911) << i;
        EXPECT_FLOAT_EQ(at(block + 1536 + kSsaoParamsAt), 1.0F / 2305) << i;
        EXPECT_FLOAT_EQ(at(block + 1536 + kSsaoParamsAt + 12), 1.0F / 911) << i;
    }
}

TEST_F(BufferTwinTest, AnUnmarkedWriteStaysOnTheHostAsOnAMacWithItsOwnVideoMemory) {
    auto managed = Managed(64 << 10);
    ASSERT_TRUE(managed);
    Write(*managed, 0, 0xA1, 256);
    EXPECT_EQ(GpuReads(managed, 0, 256), Filled(0xA1, 256));
    Write(*managed, 0, 0xC3, 256);
    EXPECT_EQ(GpuReads(managed, 0, 256), Filled(0xA1, 256));
    managed->Modified(0, 256);
    EXPECT_EQ(GpuReads(managed, 0, 256), Filled(0xC3, 256));
}

TEST_F(BufferTwinTest, AGpuWriteLandsInTheTwinThatLaterCommandsRead) {
    auto managed = Managed(64 << 10);
    auto source = Shared(256);
    ASSERT_TRUE(managed && source);
    EXPECT_EQ(GpuReads(managed, 0, 256), Filled(0, 256));
    Write(*source, 0, 0xD4, 256);
    auto commands = NewBuffer();
    ASSERT_TRUE(commands);
    ASSERT_TRUE(commands->CopyBufferToBuffer(source, 0, managed, 512, 256));
    Run(*commands);
    EXPECT_EQ(GpuReads(managed, 512, 256), Filled(0xD4, 256));
}

TEST_F(BufferTwinTest, AHostBackedManagedBufferGetsATwinToo) {
    auto managed = Managed(Device::kHostBackedSmallest * 2);
    ASSERT_TRUE(managed);
    Write(*managed, 4096, 0xE5, 256);
    EXPECT_EQ(GpuReads(managed, 4096, 256), Filled(0xE5, 256));
    EXPECT_NE(managed->handle(), managed->host_handle());
}

TEST_F(BufferTwinTest, SharedBuffersAreNeverTwinned) {
    auto shared = Shared(64 << 10);
    ASSERT_TRUE(shared);
    Write(*shared, 0, 0x11, 16);
    EXPECT_EQ(GpuReads(shared, 0, 16), Filled(0x11, 16));
    EXPECT_EQ(shared->handle(), shared->host_handle());
}

TEST_F(BufferTwinTest, PastTheBudgetABufferStaysWhereTheClientWritesIt) {
    device_->twins().SetBudget(32 << 10);
    auto managed = Managed(64 << 10);
    ASSERT_TRUE(managed);
    Write(*managed, 0, 0x22, 16);
    EXPECT_EQ(GpuReads(managed, 0, 16), Filled(0x22, 16));
    EXPECT_EQ(managed->handle(), managed->host_handle());
}

TEST_F(BufferTwinTest, PastTheBudgetCopiesOutOfAHostBackedBufferAreStillStaged) {
    if (!device_->host_backed()) GTEST_SKIP() << "the device cannot import host pages";
    device_->twins().SetBudget(32 << 10);
    auto managed = Managed(Device::kHostBackedSmallest * 2);
    ASSERT_TRUE(managed);
    Write(*managed, 0, 0x33, 16);
    EXPECT_EQ(GpuReads(managed, 0, 16), Filled(0x33, 16));
    EXPECT_FALSE(managed->on_gpu());
}

TEST_F(BufferTwinTest, AFreedTwinGivesItsBudgetBack) {
    device_->twins().SetBudget(96 << 10);
    {
        auto first = Managed(64 << 10);
        ASSERT_TRUE(first);
        EXPECT_EQ(GpuReads(first, 0, 16), Filled(0, 16));
        EXPECT_NE(first->handle(), first->host_handle());
    }
    // The queue lets go of what finished commands held just after they complete.
    for (int i = 0; i < 200 && device_->twins().used() != 0; ++i) std::this_thread::sleep_for(10ms);
    ASSERT_EQ(device_->twins().used(), 0U);
    auto second = Managed(64 << 10);
    ASSERT_TRUE(second);
    EXPECT_EQ(GpuReads(second, 0, 16), Filled(0, 16));
    EXPECT_NE(second->handle(), second->host_handle());
}

}
}
