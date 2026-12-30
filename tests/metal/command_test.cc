// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <mutex>
#include <vector>

#include "command_fixture.h"

namespace nightcap::metal {
namespace {

TEST_F(MetalCommandTest, ClearsATextureAndReadsItBack) {
    auto texture = Target(kRGBA8Unorm, 16);
    auto pixels = Shared(16 * 16 * 4);
    auto buffer = NewBuffer();
    ASSERT_TRUE(texture && pixels && buffer);
    EXPECT_EQ(buffer->status(), CommandStatus::kNotEnqueued);

    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(texture, {1.0, 0.5, 0.25, 1.0})));
    buffer->EndRenderPass();
    ASSERT_TRUE(buffer->CopyTextureToBuffer(texture, Whole(16), pixels, 0, 0));
    std::atomic<int> handled{0};
    CommandStatus seen = CommandStatus::kNotEnqueued;
    buffer->OnCompleted([&] {
        seen = buffer->status();
        ++handled;
    });
    Run(*buffer);

    EXPECT_EQ(handled.load(), 1);
    EXPECT_EQ(seen, CommandStatus::kCompleted);
    const auto* bytes = static_cast<const std::uint8_t*>(pixels->contents());
    for (const std::size_t pixel : {std::size_t{0}, std::size_t{16 * 16 - 1}}) {
        EXPECT_EQ(bytes[pixel * 4], 255);
        EXPECT_NEAR(bytes[pixel * 4 + 1], 128, 1);
        EXPECT_NEAR(bytes[pixel * 4 + 2], 64, 1);
        EXPECT_EQ(bytes[pixel * 4 + 3], 255);
    }
}

class MetalCommitHookTest : public MetalCommandTest {
protected:
    // The hook's commands run with the buffer's own, on a buffer with no drawable.
    void ExpectHookRuns() {
        auto texture = Target(kRGBA8Unorm, 16);
        auto buffer = NewBuffer();
        ASSERT_TRUE(texture && buffer);
        ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(texture, {1.0, 0.0, 0.0, 1.0})));
        buffer->EndRenderPass();
        auto hook = std::make_shared<CommitHook>();
        std::atomic<int> recorded{0}, submitted{0};
        hook->record = [&](FrameRecording& frame) {
            EXPECT_NE(frame.commands(), VK_NULL_HANDLE);
            frame.Use(texture, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            ++recorded;
        };
        hook->submitted = [&](bool ok) {
            EXPECT_TRUE(ok);
            ++submitted;
        };
        buffer->OnCommit(hook);
        Run(*buffer);
        EXPECT_EQ(recorded.load(), 1);
        EXPECT_EQ(submitted.load(), 1);
        EXPECT_EQ(texture->submitted_layout(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);

        auto plain = NewBuffer();
        ASSERT_TRUE(plain);
        Run(*plain);
        EXPECT_EQ(recorded.load(), 1);  // a hook runs on its own buffer only
    }
};
class MetalWorkerCommitHookTest : public MetalCommitHookTest {
protected:
    bool EncodesOnWorker() const override { return true; }
};

TEST_F(MetalCommitHookTest, RecordsIntoItsBufferAndHearsTheSubmit) { ExpectHookRuns(); }
TEST_F(MetalWorkerCommitHookTest, RunsForABufferEncodedOnTheWorker) { ExpectHookRuns(); }

TEST_F(MetalCommandTest, UploadsARegionWithARowPitchAndReadsItBack) {
    auto texture = Target(kRGBA8Unorm, 8);
    // 2x2 pixels in rows of 16 bytes: the second half of each row is padding.
    auto source = Shared(32);
    auto pixels = Shared(8 * 8 * 4);
    ASSERT_TRUE(texture && source && pixels);
    auto* in = static_cast<std::uint8_t*>(source->contents());
    std::memset(in, 0xEE, 32);
    for (std::uint8_t i = 0; i < 8; ++i) in[i] = i, in[16 + i] = static_cast<std::uint8_t>(100 + i);

    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer);
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(texture, {0, 0, 0, 0})));
    buffer->EndRenderPass();
    ASSERT_TRUE(buffer->CopyBufferToTexture(source, 0, 16, texture, {0, 0, {4, 2, 0}, {2, 2, 1}}));
    ASSERT_TRUE(buffer->CopyTextureToBuffer(texture, Whole(8), pixels, 0, 0));
    Run(*buffer);

    const auto* out = static_cast<const std::uint8_t*>(pixels->contents());
    const auto at = [&](std::size_t x, std::size_t y) { return out + (y * 8 + x) * 4; };
    EXPECT_EQ(std::memcmp(at(4, 2), in, 8), 0);
    EXPECT_EQ(std::memcmp(at(4, 3), in + 16, 8), 0);
    EXPECT_EQ(at(3, 2)[0], 0);
    EXPECT_EQ(at(6, 2)[0], 0);
}

// Metal runs buffers in the order they are committed, which need not be the order they were encoded in.
TEST_F(MetalCommandTest, BuffersCommittedOutOfEncodingOrderLeaveTheLayoutTheQueueRan) {
    auto texture = Target(kRGBA8Unorm, 4);
    auto source = Shared(4 * 4 * 4);
    auto pixels = Shared(4 * 4 * 4);
    ASSERT_TRUE(texture && source && pixels);
    auto clear = NewBuffer();
    ASSERT_TRUE(clear);
    ASSERT_TRUE(clear->BeginRenderPass(ClearPass(texture, {0, 0, 0, 1})));
    clear->EndRenderPass();
    Run(*clear);

    auto upload = NewBuffer();
    auto readback = NewBuffer();
    ASSERT_TRUE(upload && readback);
    ASSERT_TRUE(upload->CopyBufferToTexture(source, 0, 16, texture, Whole(4)));
    ASSERT_TRUE(readback->CopyTextureToBuffer(texture, Whole(4), pixels, 0, 0));
    Run(*readback);
    Run(*upload);
    EXPECT_EQ(texture->submitted_layout(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);

    // The next buffer starts from the layout the upload left.
    auto after = NewBuffer();
    ASSERT_TRUE(after);
    ASSERT_TRUE(after->CopyTextureToBuffer(texture, Whole(4), pixels, 0, 0));
    Run(*after);
    EXPECT_EQ(texture->submitted_layout(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
}

// A load commits hundreds at once, more than the queue keeps spare.
TEST_F(MetalCommandTest, CompletesABurstOfBuffersInFlightInOrder) {
    auto target = Shared(4 * 200);
    ASSERT_TRUE(target);
    std::vector<std::unique_ptr<CommandBuffer>> buffers;
    std::vector<int> finished;
    std::mutex lock;
    for (int round = 0; round < 2; ++round) {
        for (int i = 0; i < 100; ++i) {
            auto source = Shared(4);
            auto buffer = NewBuffer();
            ASSERT_TRUE(source && buffer);
            const int n = round * 100 + i;
            std::memcpy(source->contents(), &n, 4);
            ASSERT_TRUE(buffer->CopyBufferToBuffer(source, 0, target, 4 * static_cast<std::uint64_t>(n), 4));
            buffer->OnCompleted([&, n] {
                const std::lock_guard guard(lock);
                finished.push_back(n);
            });
            ASSERT_TRUE(buffer->Commit());
            buffers.push_back(std::move(buffer));
        }
        buffers.back()->WaitUntilCompleted();
    }
    for (auto& buffer : buffers) {
        buffer->WaitUntilCompleted();
        EXPECT_EQ(buffer->status(), CommandStatus::kCompleted);
    }
    const auto* out = static_cast<const int*>(target->contents());
    for (int n = 0; n < 200; ++n) EXPECT_EQ(out[n], n);
    const std::lock_guard guard(lock);
    ASSERT_EQ(finished.size(), 200U);
    EXPECT_TRUE(std::ranges::is_sorted(finished));
}

// Metal runs a buffer's blits in order: a copy sees what the one before it
// wrote, and does not overwrite what the one before it still reads.
TEST_F(MetalCommandTest, CopiesInOneBufferSeeEachOther) {
    constexpr std::uint64_t kSize = 64 << 10;
    auto first = Shared(kSize);
    auto second = Shared(kSize);
    auto middle = Buffer::Create(device_, kSize, StorageMode::kPrivate);
    auto read_first = Shared(kSize);
    auto read_second = Shared(kSize);
    ASSERT_TRUE(first && second && middle && read_first && read_second);
    std::memset(first->contents(), 0x11, kSize);
    std::memset(second->contents(), 0x22, kSize);
    for (int round = 0; round < 20; ++round) {
        std::memset(read_first->contents(), 0, kSize);
        std::memset(read_second->contents(), 0, kSize);
        auto buffer = NewBuffer();
        ASSERT_TRUE(buffer);
        ASSERT_TRUE(buffer->CopyBufferToBuffer(first, 0, *middle, 0, kSize));
        ASSERT_TRUE(buffer->CopyBufferToBuffer(*middle, 0, read_first, 0, kSize));
        ASSERT_TRUE(buffer->CopyBufferToBuffer(second, 0, *middle, 0, kSize));
        ASSERT_TRUE(buffer->CopyBufferToBuffer(*middle, 0, read_second, 0, kSize));
        Run(*buffer);
        const auto* a = static_cast<const std::uint8_t*>(read_first->contents());
        const auto* b = static_cast<const std::uint8_t*>(read_second->contents());
        ASSERT_TRUE(std::all_of(a, a + kSize, [](std::uint8_t v) { return v == 0x11; })) << "round " << round;
        ASSERT_TRUE(std::all_of(b, b + kSize, [](std::uint8_t v) { return v == 0x22; })) << "round " << round;
    }
}

// Across command buffers too: Metal runs a queue's buffers in commit order.
TEST_F(MetalCommandTest, LaterBuffersSeeEarlierCopies) {
    constexpr std::uint64_t kSize = 64 << 10;
    auto first = Shared(kSize);
    auto second = Shared(kSize);
    auto middle = Buffer::Create(device_, kSize, StorageMode::kPrivate);
    auto read_first = Shared(kSize);
    auto read_second = Shared(kSize);
    ASSERT_TRUE(first && second && middle && read_first && read_second);
    std::memset(first->contents(), 0x11, kSize);
    std::memset(second->contents(), 0x22, kSize);
    for (int round = 0; round < 20; ++round) {
        std::memset(read_first->contents(), 0, kSize);
        std::memset(read_second->contents(), 0, kSize);
        const std::array<std::pair<std::shared_ptr<Buffer>, std::shared_ptr<Buffer>>, 4> copies{
            {{first, *middle}, {*middle, read_first}, {second, *middle}, {*middle, read_second}}};
        std::unique_ptr<CommandBuffer> last;
        for (const auto& [from, to] : copies) {
            last = NewBuffer();
            ASSERT_TRUE(last);
            ASSERT_TRUE(last->CopyBufferToBuffer(from, 0, to, 0, kSize));
            ASSERT_TRUE(last->Commit());
        }
        last->WaitUntilCompleted();
        const auto* a = static_cast<const std::uint8_t*>(read_first->contents());
        const auto* b = static_cast<const std::uint8_t*>(read_second->contents());
        ASSERT_TRUE(std::all_of(a, a + kSize, [](std::uint8_t v) { return v == 0x11; })) << "round " << round;
        ASSERT_TRUE(std::all_of(b, b + kSize, [](std::uint8_t v) { return v == 0x22; })) << "round " << round;
    }
}

TEST_F(MetalCommandTest, CopiesBetweenAndWithinBuffers) {
    auto source = Shared(16);
    auto target = Shared(16);
    auto buffer = NewBuffer();
    ASSERT_TRUE(source && target && buffer);
    auto* in = static_cast<std::uint8_t*>(source->contents());
    for (std::uint8_t i = 0; i < 16; ++i) in[i] = i;
    std::memset(target->contents(), 0xFF, 16);

    ASSERT_TRUE(buffer->CopyBufferToBuffer(source, 4, target, 8, 4));
    ASSERT_TRUE(buffer->CopyBufferToBuffer(source, 0, source, 8, 8));
    EXPECT_FALSE(buffer->CopyBufferToBuffer(source, 0, target, 0, 0));
    EXPECT_FALSE(buffer->CopyBufferToBuffer(source, 12, target, 0, 8));
    EXPECT_FALSE(buffer->CopyBufferToBuffer(source, 0, target, 12, 8));
    EXPECT_FALSE(buffer->CopyBufferToBuffer(source, 17, target, 0, 1));
    EXPECT_FALSE(buffer->CopyBufferToBuffer(source, 0, source, 4, 8));
    Run(*buffer);
    EXPECT_FALSE(buffer->CopyBufferToBuffer(source, 0, target, 0, 4));

    const auto* out = static_cast<const std::uint8_t*>(target->contents());
    EXPECT_EQ(out[7], 0xFF);
    EXPECT_EQ(out[8], 4);
    EXPECT_EQ(out[11], 7);
    EXPECT_EQ(out[12], 0xFF);
    EXPECT_EQ(in[8], 0);
    EXPECT_EQ(in[15], 7);
}

TEST_F(MetalCommandTest, ClearsDepthAndResolvesMultisampledColour) {
    if (!SupportsSampleCount(device_->capabilities(), 4)) GTEST_SKIP() << "no 4x multisampling";
    auto colour = Target(kRGBA8Unorm, 8, 4);
    auto resolved = Target(kRGBA8Unorm, 8);
    auto depth = Target(kDepth32Float, 8, 4);
    auto pixels = Shared(8 * 8 * 4);
    auto buffer = NewBuffer();
    ASSERT_TRUE(colour && resolved && depth && pixels && buffer);

    RenderPass pass = ClearPass(colour, {0.0, 1.0, 0.0, 1.0});
    pass.colors[0].store = StoreAction::kMultisampleResolve;
    pass.colors[0].resolve_texture = resolved;
    pass.depth.texture = depth;
    pass.depth.load = LoadAction::kClear;
    pass.depth.clear[0] = 1.0;
    ASSERT_TRUE(buffer->BeginRenderPass(pass));
    buffer->EndRenderPass();
    ASSERT_TRUE(buffer->CopyTextureToBuffer(resolved, Whole(8), pixels, 0, 0));
    Run(*buffer);

    const auto* bytes = static_cast<const std::uint8_t*>(pixels->contents());
    EXPECT_EQ(bytes[0], 0);
    EXPECT_EQ(bytes[1], 255);
    EXPECT_EQ(bytes[3], 255);
}

TEST_F(MetalCommandTest, ALoadOfAnUndrawnTextureIsNotAnError) {
    auto texture = Target(kRGBA8Unorm, 4);
    auto buffer = NewBuffer();
    ASSERT_TRUE(texture && buffer);
    RenderPass pass = ClearPass(texture, {});
    pass.colors[0].load = LoadAction::kLoad;
    ASSERT_TRUE(buffer->BeginRenderPass(pass));
    Run(*buffer);  // Commit ends the pass.
}

TEST_F(MetalCommandTest, RejectsPassesAndCopiesThatCannotWork) {
    auto texture = Target(kRGBA8Unorm, 8);
    auto unread = Target(kRGBA8Unorm, 8);
    auto pixels = Shared(8 * 8 * 4);
    auto buffer = NewBuffer();
    ASSERT_TRUE(texture && unread && pixels && buffer);

    EXPECT_FALSE(buffer->BeginRenderPass(RenderPass{}));
    RenderPass missing_level = ClearPass(texture, {});
    missing_level.colors[0].level = 3;
    EXPECT_FALSE(buffer->BeginRenderPass(missing_level));

    EXPECT_FALSE(buffer->CopyTextureToBuffer(unread, Whole(8), pixels, 0, 0));
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(texture, {})));
    EXPECT_FALSE(buffer->BeginRenderPass(ClearPass(texture, {})));
    EXPECT_FALSE(buffer->CopyTextureToBuffer(texture, Whole(8), pixels, 0, 0));
    EXPECT_FALSE(buffer->CopyBufferToBuffer(pixels, 0, pixels, 128, 4));
    buffer->EndRenderPass();

    EXPECT_FALSE(buffer->CopyTextureToBuffer(texture, {1, 0, {0, 0, 0}, {4, 4, 1}}, pixels, 0, 0));
    EXPECT_FALSE(buffer->CopyTextureToBuffer(texture, {0, 1, {0, 0, 0}, {8, 8, 1}}, pixels, 0, 0));
    EXPECT_FALSE(buffer->CopyTextureToBuffer(texture, {0, 0, {4, 0, 0}, {8, 8, 1}}, pixels, 0, 0));
    EXPECT_FALSE(buffer->CopyTextureToBuffer(texture, {0, 0, {-1, 0, 0}, {8, 8, 1}}, pixels, 0, 0));
    EXPECT_FALSE(buffer->CopyTextureToBuffer(texture, {0, 0, {0, 0, 0}, {8, 0, 1}}, pixels, 0, 0));
    EXPECT_FALSE(buffer->CopyTextureToBuffer(texture, Whole(8), pixels, 4, 0));
    EXPECT_FALSE(buffer->CopyTextureToBuffer(texture, Whole(8), pixels, 0, 30));
    EXPECT_FALSE(buffer->CopyTextureToBuffer(texture, Whole(8), pixels, 0, 16));
    EXPECT_FALSE(buffer->CopyBufferToTexture(pixels, 1000, 0, texture, Whole(8)));
    Run(*buffer);

    EXPECT_FALSE(buffer->Commit());
    EXPECT_FALSE(buffer->BeginRenderPass(ClearPass(texture, {})));
    EXPECT_FALSE(buffer->CopyTextureToBuffer(texture, Whole(8), pixels, 0, 0));
}

TEST_F(MetalCommandTest, AnUncommittedBufferIsDroppedAndLeavesLayoutsAsTheyWere) {
    auto texture = Target(kRGBA8Unorm, 4);
    auto pixels = Shared(64);
    ASSERT_TRUE(texture && pixels);
    auto drawn = NewBuffer();
    ASSERT_TRUE(drawn);
    ASSERT_TRUE(drawn->BeginRenderPass(ClearPass(texture, {1, 0, 0, 1})));
    drawn->EndRenderPass();
    ASSERT_TRUE(drawn->CopyTextureToBuffer(texture, Whole(4), pixels, 0, 0));
    Run(*drawn);
    const VkImageLayout before = texture->recorded_layout();
    {
        auto dropped = NewBuffer();
        ASSERT_TRUE(dropped);
        ASSERT_TRUE(dropped->BeginRenderPass(ClearPass(texture, {})));
        for (int i = 0; i < 600; ++i) dropped->SetViewport({});
        dropped->EndRenderPass();
        dropped->WaitUntilCompleted();
        EXPECT_EQ(dropped->status(), CommandStatus::kNotEnqueued);
    }
    auto settle = NewBuffer();
    ASSERT_TRUE(settle);
    Run(*settle);
    EXPECT_EQ(texture->recorded_layout(), before);
    EXPECT_EQ(texture->submitted_layout(), before);
    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer);
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(texture, {})));
    Run(*buffer);
}

TEST_F(MetalCommandTest, AFinishedBufferLetsGoOfWhatWasBound) {
    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer);
    std::weak_ptr<Texture> texture_seen;
    std::weak_ptr<Buffer> data_seen;
    {
        auto texture = Target(kRGBA8Unorm, 4);
        auto data = Shared(256);
        ASSERT_TRUE(texture && data);
        texture_seen = texture;
        data_seen = data;
        buffer->SetTexture(air::Stage::kFragment, 0, texture);
        buffer->SetBuffer(air::Stage::kVertex, 0, data, 0);
    }
    Run(*buffer);
    EXPECT_TRUE(texture_seen.expired());
    EXPECT_TRUE(data_seen.expired());
}

TEST_F(MetalCommandTest, BuffersFinishInOrderAndOutliveTheirObjects) {
    auto texture = Target(kRGBA8Unorm, 4);
    ASSERT_TRUE(texture);
    std::vector<int> order;
    std::mutex lock;
    for (int i = 0; i < 8; ++i) {
        auto buffer = NewBuffer();
        ASSERT_TRUE(buffer);
        ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(texture, {})));
        buffer->OnCompleted([&, i] {
            const std::lock_guard guard(lock);
            order.push_back(i);
        });
        ASSERT_TRUE(buffer->Commit());
    }
    queue_.reset();  // waits for all eight
    EXPECT_EQ(order, (std::vector<int>{0, 1, 2, 3, 4, 5, 6, 7}));
}

class MetalWindowTest : public MetalCommandTest {
protected:
    void SetUp() override {
        MetalCommandTest::SetUp();
        if (IsSkipped() || HasFatalFailure()) return;
        window_ = SDL_CreateWindow("Nightcap Metal test", 640, 360, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
        ASSERT_NE(window_, nullptr) << SDL_GetError();
    }
    void TearDown() override {
        if (layer_ != nullptr) layer_->Close();
        layer_.reset();
        if (window_ != nullptr) SDL_DestroyWindow(window_);
        MetalCommandTest::TearDown();
    }

    bool OpensWindows() const override { return true; }

    void PresentFrames(int count) {
        int presented = 0;
        for (int i = 0; i < count; ++i) {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
            }
            int width = 0, height = 0;
            ASSERT_TRUE(SDL_GetWindowSizeInPixels(window_, &width, &height));
            layer_->SetDrawableSize(static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height));
            auto drawable = layer_->NextDrawable();
            ASSERT_TRUE(drawable) << drawable.error().message;
            if (*drawable == nullptr) continue;
            EXPECT_TRUE((*drawable)->texture->is_drawable());
            EXPECT_EQ((*drawable)->texture->descriptor().width, static_cast<std::uint32_t>(width));
            auto buffer = NewBuffer();
            ASSERT_TRUE(buffer);
            ASSERT_TRUE(buffer->BeginRenderPass(ClearPass((*drawable)->texture, {0.1, 0.2, 0.6, 1.0})));
            buffer->PresentDrawable(*drawable);
            const Result<void> committed = buffer->Commit();
            ASSERT_TRUE(committed) << committed.error().message;
            ++presented;
        }
        EXPECT_GT(presented, 0);
    }

    SDL_Window* window_ = nullptr;
    std::shared_ptr<Layer> layer_;
};

TEST_F(MetalWindowTest, PresentsDrawablesAndFollowsAResize) {
    auto layer = Layer::Create(device_, window_);
    ASSERT_TRUE(layer) << layer.error().message;
    layer_ = std::move(*layer);
    PresentFrames(20);
    ASSERT_TRUE(SDL_SetWindowSize(window_, 800, 450));
    ASSERT_TRUE(SDL_SyncWindow(window_));
    PresentFrames(20);
    queue_.reset();
}

class MovingSquare final : public graphics::OverlaySource {
public:
    void NoteView(std::uint32_t, std::uint32_t, float) override {
        // Still for a while, then moving every frame.
        if (++views_ < 10 && frame_ != nullptr) return;
        auto frame = std::make_shared<graphics::OverlayFrame>();
        frame->layers[0] = {square_, views_, 4, 1.0F};
        frame->count = 1;
        frame_ = std::move(frame);
    }
    std::shared_ptr<const graphics::OverlayFrame> Frame() const override { return frame_; }
    int views() const { return views_; }

private:
    int views_ = 0;
    std::shared_ptr<const graphics::OverlayBitmap> square_ = [] {
        auto bitmap = std::make_shared<graphics::OverlayBitmap>();
        bitmap->id = 1;
        bitmap->width = bitmap->height = 8;
        bitmap->rgba.assign(8 * 8 * 4, 255);
        return bitmap;
    }();
    std::shared_ptr<const graphics::OverlayFrame> frame_;
};

TEST_F(MetalWindowTest, TheOverlayGoesOutWithEachFrame) {
    auto layer = Layer::Create(device_, window_);
    ASSERT_TRUE(layer) << layer.error().message;
    layer_ = std::move(*layer);
    const auto source = std::make_shared<MovingSquare>();
    graphics::SetOverlaySource(source);
    PresentFrames(20);
    // Not the window's size: X11 scales these, and draws the overlay after that.
    for (int i = 0; i < 20; ++i) {
        layer_->SetDrawableSize(320, 180);
        auto drawable = layer_->NextDrawable();
        ASSERT_TRUE(drawable) << drawable.error().message;
        if (*drawable == nullptr) continue;
        auto buffer = NewBuffer();
        ASSERT_TRUE(buffer);
        ASSERT_TRUE(buffer->BeginRenderPass(ClearPass((*drawable)->texture, {0.1, 0.2, 0.6, 1.0})));
        buffer->PresentDrawable(*drawable);
        ASSERT_TRUE(buffer->Commit());
    }
    PresentFrames(20);
    queue_.reset();
    layer_->Close();
    graphics::SetOverlaySource(nullptr);
    EXPECT_GE(source->views(), 40);
}

// The client draws a frame in one command buffer and presents it from the
// next: the first to run must wait until the image is acquired.
TEST_F(MetalWindowTest, TheFirstCommandsToDrawWaitForTheImage) {
    auto layer = Layer::Create(device_, window_);
    ASSERT_TRUE(layer) << layer.error().message;
    layer_ = std::move(*layer);
    for (int i = 0; i < 10; ++i) {
        auto drawable = layer_->NextDrawable();
        ASSERT_TRUE(drawable) << drawable.error().message;
        ASSERT_NE(*drawable, nullptr);
        const std::shared_ptr<Texture>& texture = (*drawable)->texture;
        EXPECT_NE(texture->acquire_wait(), VK_NULL_HANDLE);
        auto draw = NewBuffer();
        ASSERT_TRUE(draw && draw->BeginRenderPass(ClearPass(texture, {0.6, 0.2, 0.1, 1.0})));
        draw->EndRenderPass();
        ASSERT_TRUE(draw->Commit());
        draw->WaitUntilScheduled();
        EXPECT_EQ(texture->acquire_wait(), VK_NULL_HANDLE);
        auto present = NewBuffer();
        ASSERT_TRUE(present);
        present->PresentDrawable(*drawable);
        const Result<void> committed = present->Commit();
        ASSERT_TRUE(committed) << committed.error().message;
    }
    queue_.reset();
}

// Roblox replaces its command queue when it restarts its app, as on an account
// switch, and keeps drawing to the same window.
TEST_F(MetalWindowTest, ANewQueueDrawsAfterTheOldOneIsGone) {
    auto layer = Layer::Create(device_, window_);
    ASSERT_TRUE(layer) << layer.error().message;
    layer_ = std::move(*layer);
    PresentFrames(10);
    auto replacement = CommandQueue::Create(device_, EncodesOnWorker());
    ASSERT_TRUE(replacement) << replacement.error().message;
    queue_ = *replacement;
    PresentFrames(10);
    queue_.reset();
}

TEST_F(MetalWindowTest, AnUndrawnDrawableCanBePresented) {
    auto layer = Layer::Create(device_, window_);
    ASSERT_TRUE(layer) << layer.error().message;
    layer_ = std::move(*layer);
    auto drawable = layer_->NextDrawable();
    ASSERT_TRUE(drawable) << drawable.error().message;
    ASSERT_NE(*drawable, nullptr);
    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer);
    buffer->PresentDrawable(*drawable);
    buffer->PresentDrawable(nullptr);
    Run(*buffer);
    auto pixels = Shared(4);
    auto copy = NewBuffer();
    ASSERT_TRUE(pixels && copy);
    EXPECT_FALSE(copy->CopyTextureToBuffer((*drawable)->texture, {0, 0, {0, 0, 0}, {1, 1, 1}}, pixels, 0, 0));
}

TEST_F(MetalWindowTest, AClosedLayerGivesNoDrawablesAndRefusesToPresent) {
    auto layer = Layer::Create(device_, window_);
    ASSERT_TRUE(layer) << layer.error().message;
    layer_ = std::move(*layer);
    auto drawable = layer_->NextDrawable();
    ASSERT_TRUE(drawable && *drawable != nullptr);
    // Encoded while the image lived, committed after it died.
    auto offscreen = Target(kRGBA8Unorm, 4);
    auto stale = NewBuffer();
    ASSERT_TRUE(offscreen && stale);
    ASSERT_TRUE(stale->BeginRenderPass(ClearPass(offscreen, {})));
    stale->EndRenderPass();
    ASSERT_TRUE(stale->BeginRenderPass(ClearPass((*drawable)->texture, {})));
    stale->PresentDrawable(*drawable);
    int handled = 0;
    stale->OnCompleted([&] { ++handled; });

    layer_->Close();
    EXPECT_FALSE((*drawable)->texture->IsLive());
    layer_->SetDrawableSize(100, 100);
    auto next = layer_->NextDrawable();
    ASSERT_TRUE(next);
    EXPECT_EQ(*next, nullptr);
    EXPECT_FALSE(layer_->Present(**drawable));

    EXPECT_FALSE(stale->Commit());
    stale->WaitUntilCompleted();
    EXPECT_EQ(stale->status(), CommandStatus::kError);
    EXPECT_EQ(handled, 1);
    EXPECT_EQ(offscreen->recorded_layout(), VK_IMAGE_LAYOUT_UNDEFINED);

    auto late = NewBuffer();
    ASSERT_TRUE(late);
    EXPECT_FALSE(late->BeginRenderPass(ClearPass((*drawable)->texture, {})));
    late->PresentDrawable(*drawable);
    ASSERT_TRUE(late->BeginRenderPass(ClearPass(offscreen, {})));
    Run(*late);  // the dead drawable is dropped, the rest runs
}

class MetalWorkerWindowTest : public MetalWindowTest {
protected:
    bool EncodesOnWorker() const override { return true; }
};

TEST_F(MetalWorkerWindowTest, PresentsFramesEncodedOnTheWorkerAndFollowsAResize) {
    auto layer = Layer::Create(device_, window_);
    ASSERT_TRUE(layer) << layer.error().message;
    layer_ = std::move(*layer);
    PresentFrames(30);
    ASSERT_TRUE(SDL_SetWindowSize(window_, 800, 450));
    ASSERT_TRUE(SDL_SyncWindow(window_));
    PresentFrames(30);
    queue_.reset();
}

TEST(MetalLayer, NeedsAWindow) { EXPECT_FALSE(Layer::Create(nullptr, nullptr)); }

}
}
