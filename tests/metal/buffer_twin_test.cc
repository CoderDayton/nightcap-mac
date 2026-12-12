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

// AO sizes the client keeps in many blocks are fitted once, never shrunk again.
TEST_F(BufferTwinTest, SizesKeptInManyBlocksAreFittedOnce) {
    auto managed = Managed(64 << 10);
    ASSERT_TRUE(managed);
    auto* const contents = static_cast<std::byte*>(managed->contents());
    constexpr std::uint64_t kBlocks = 6;
    constexpr std::uint64_t kStride = 2048;
    const float ssao[4] = {1.0F / 3440, 1.0F / 1360, 1.0F / 3440, 1.0F / 1360};
    for (std::uint64_t i = 0; i < kBlocks; ++i) {
        std::byte* const block = contents + kStride * i;
        std::memcpy(block + 1536 + kSsaoParamsAt, ssao, sizeof ssao);
    }
    for (int frame = 0; frame < 3; ++frame) {
        for (std::uint64_t i = 0; i < kBlocks; ++i) {
            StageBindings stage;
            stage.buffers[1] = {managed, kStride * i + 1536};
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
        EXPECT_FLOAT_EQ(at(block + 1536 + kSsaoParamsAt), 1.0F / 2305) << i;
        EXPECT_FLOAT_EQ(at(block + 1536 + kSsaoParamsAt + 12), 1.0F / 911) << i;
    }
}

// AO steps one texel by 1 / the size asked: on images made smaller each becomes 1 / made, once.
TEST_F(BufferTwinTest, AoTexelStepsFollowTheImagesMadeSmaller) {
    auto managed = Managed(64 << 10);
    ASSERT_TRUE(managed);
    auto* const contents = static_cast<std::byte*>(managed->contents());
    // CB1 of the depth pass and of a blur, as the client wrote them at 3440x1360.
    const float depth[12] = {3440, 1360, 1.0F / 3440, 1.0F / 1360, 1, 1, 0, 0, 0, 0, 0, 0};
    const float blur[12] = {860, 340, 1.0F / 860, 1.0F / 340, 1, 1, 1, 1, 1.0F / 860, 0, 4.50617F, 0};
    std::memcpy(contents + 1024, depth, sizeof depth);
    std::memcpy(contents + 4096, blur, sizeof blur);
    managed->Modified(0, 8192);
    const AoSize screen{{3440, 1360}, {2305, 911}};
    const AoSize quarter{{860, 340}, {576, 228}};
    StageBindings stage;
    for (int frame = 0; frame < 2; ++frame) {
        stage.buffers[1] = {managed, 1024};
        ScaleAoSteps(stage, 1, std::array{quarter, screen});
        stage.buffers[1] = {managed, 4096};
        ScaleAoSteps(stage, 1, std::array{quarter});
    }
    const auto gpu = [&](std::uint64_t offset) {
        const std::vector<std::uint8_t> bytes = GpuReads(managed, offset, sizeof(float));
        float value = 0.0F;
        if (bytes.size() == sizeof value) std::memcpy(&value, bytes.data(), sizeof value);
        return value;
    };
    EXPECT_FLOAT_EQ(gpu(1024), 3440);
    EXPECT_FLOAT_EQ(gpu(1024 + kTextureStepAt), 1.0F / 2305);
    EXPECT_FLOAT_EQ(gpu(1024 + kTextureStepAt + 4), 1.0F / 911);
    EXPECT_FLOAT_EQ(gpu(4096), 860);
    EXPECT_FLOAT_EQ(gpu(4096 + kTextureStepAt), 1.0F / 576);
    EXPECT_FLOAT_EQ(gpu(4096 + kTextureStepAt + 4), 1.0F / 228);
    EXPECT_FLOAT_EQ(gpu(4096 + kSsaoParamsAt), 1.0F / 576);
    EXPECT_FLOAT_EQ(gpu(4096 + kSsaoParamsAt + 4), 0);
    EXPECT_FLOAT_EQ(gpu(4096 + kSsaoParamsAt + 8), 4.50617F);
    EXPECT_FLOAT_EQ(gpu(4096 + 16), 1);
}

// At 50% the screen's made size is the half image's asked size: a step fitted
// to the screen must not be taken for the half image's and fitted again.
TEST_F(BufferTwinTest, AnAoStepFittedAtHalfScaleIsNotFittedAgain) {
    auto managed = Managed(64 << 10);
    ASSERT_TRUE(managed);
    auto* const contents = static_cast<std::byte*>(managed->contents());
    const float depth[12] = {3440, 1360, 1.0F / 3440, 1.0F / 1360, 1, 1, 0, 0, 0, 0, 0, 0};
    // A half-size pass's own step, which is the screen's fitted value.
    const float own[12] = {1720, 680, 1.0F / 1720, 1.0F / 680, 1, 1, 0, 0, 0, 0, 0, 0};
    std::memcpy(contents + 1024, depth, sizeof depth);
    std::memcpy(contents + 4096, own, sizeof own);
    managed->Modified(0, 8192);
    const AoSize screen{{3440, 1360}, {1720, 680}};
    const AoSize half{{1720, 680}, {860, 340}};
    StageBindings stage;
    for (int frame = 0; frame < 2; ++frame) {
        stage.buffers[1] = {managed, 1024};
        ScaleAoSteps(stage, 1, std::array{half, screen});
        stage.buffers[1] = {managed, 4096};
        ScaleAoSteps(stage, 1, std::array{screen, half});
    }
    const auto gpu = [&](std::uint64_t offset) {
        const std::vector<std::uint8_t> bytes = GpuReads(managed, offset, sizeof(float));
        float value = 0.0F;
        if (bytes.size() == sizeof value) std::memcpy(&value, bytes.data(), sizeof value);
        return value;
    };
    EXPECT_FLOAT_EQ(gpu(1024 + kTextureStepAt), 1.0F / 1720);
    EXPECT_FLOAT_EQ(gpu(1024 + kTextureStepAt + 4), 1.0F / 680);
    EXPECT_FLOAT_EQ(gpu(4096 + kTextureStepAt), 1.0F / 860);
    EXPECT_FLOAT_EQ(gpu(4096 + kTextureStepAt + 4), 1.0F / 340);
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
