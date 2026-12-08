// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CPU cost of encoding a frame shaped like a busy Roblox scene: 55 passes of
// 138 indexed draws, uniforms rebound at a new offset every draw, textures
// switched every textured draw. Runs only with NIGHTCAP_ENCODE_BENCH=1 (and
// NIGHTCAP_SDL_TEST=1); NIGHTCAP_TEST_ENCODE_THREAD=1 records on this thread
// and replays on the encode thread, as the game does.

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "../air/assembly.h"
#include "command_fixture.h"
#include "metal/recorder.h"
#include "test_shaders.h"

namespace nightcap::metal {
namespace {

using air::Stage;

constexpr std::uint64_t kVertexFormatFloat4 = 31;
constexpr std::size_t kPasses = 55;
constexpr std::size_t kDrawsPerPass = 138;
constexpr std::size_t kPipelines = 8;
constexpr std::size_t kTextures = 64;
constexpr int kWarmFrames = 30;
constexpr int kFrames = 200;
constexpr std::uint64_t kUniformBytes = 1 << 20;

class EncodeBench : public MetalCommandTest {
protected:
    void SetUp() override {
        if (std::getenv("NIGHTCAP_ENCODE_BENCH") == nullptr) GTEST_SKIP() << "set NIGHTCAP_ENCODE_BENCH=1 to benchmark";
        MetalCommandTest::SetUp();
    }

    std::shared_ptr<Function> Shader(const char* text, Stage stage) {
        std::string error;
        const std::vector<std::byte> bitcode = air::Assemble(text, &error);
        EXPECT_FALSE(bitcode.empty()) << error;
        const auto library = Library::Create(device_, air::WrapMetallib("main0", stage, bitcode));
        EXPECT_TRUE(library) << (library ? "" : library.error().message);
        return library ? (*library)->Find("main0") : nullptr;
    }
};

TEST_F(EncodeBench, ABusyFrame) {
    const auto vertex = Shader(kVertexShader, Stage::kVertex);
    const auto tint = Shader(kTintFragmentShader, Stage::kFragment);
    const auto sampled = Shader(kTextureFragmentShader, Stage::kFragment);
    ASSERT_TRUE(vertex && tint && sampled);
    std::vector<std::shared_ptr<RenderPipeline>> pipelines;
    for (std::size_t i = 0; i < kPipelines; ++i) {
        RenderPipelineDescriptor descriptor;
        descriptor.vertex = vertex;
        descriptor.fragment = i % 2 == 0 ? tint : sampled;
        descriptor.colors[0].pixel_format = kRGBA8Unorm;
        descriptor.attributes[0] = {kVertexFormatFloat4, 0, 0};
        descriptor.attributes[1] = {kVertexFormatFloat4, 16, 0};
        descriptor.layouts[0].stride = 32;
        auto made = RenderPipeline::Create(device_, descriptor);
        ASSERT_TRUE(made) << made.error().message;
        pipelines.emplace_back(std::move(*made));
    }
    std::vector<std::shared_ptr<Texture>> textures;
    for (std::size_t i = 0; i < kTextures; ++i) textures.push_back(Target(kRGBA8Unorm, 8));
    std::vector<std::shared_ptr<Texture>> targets;
    for (int i = 0; i < 4; ++i) targets.push_back(Target(kRGBA8Unorm, 64));
    auto sampler = Sampler::Create(device_, {});
    ASSERT_TRUE(sampler);
    const std::shared_ptr<Sampler> shared_sampler = std::move(*sampler);
    const auto vertices = Shared(4096);
    const auto uniforms = Shared(kUniformBytes);
    const auto indices = Shared(64);
    std::memset(vertices->contents(), 0, 4096);
    std::memset(uniforms->contents(), 0, kUniformBytes);
    const std::uint16_t triangle[] = {0, 1, 2, 0};
    std::memcpy(indices->contents(), triangle, sizeof(triangle));

    // Textures start in a layout draws can sample.
    {
        auto clear = NewBuffer();
        for (const auto& texture : textures) {
            ASSERT_TRUE(clear->BeginRenderPass(ClearPass(texture, {0, 0, 0, 1})));
            clear->EndRenderPass();
        }
        Run(*clear);
    }

    std::vector<double> record_us;
    std::vector<double> replay_us;
    for (int frame = 0; frame < kWarmFrames + kFrames; ++frame) {
        (void)TakeEncodeThreadCost();
        const auto start = std::chrono::steady_clock::now();
        auto buffer = NewBuffer();
        std::uint64_t uniform = 0;
        std::size_t texture = 0;
        for (std::size_t pass = 0; pass < kPasses; ++pass) {
            ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(targets[pass % targets.size()], {0, 0, 0, 1})));
            for (std::size_t draw = 0; draw < kDrawsPerPass; ++draw) {
                const std::size_t which = (pass * 3 + draw / 16) % kPipelines;
                if (draw % 16 == 0) buffer->SetRenderPipeline(pipelines[which]);
                buffer->SetBuffer(Stage::kVertex, 0, vertices, std::uint64_t{draw % 32} * 32);
                buffer->SetBuffer(Stage::kVertex, 1, uniforms, uniform);
                uniform = (uniform + 256) % kUniformBytes;
                if (which % 2 == 0) {
                    buffer->SetBuffer(Stage::kFragment, 0, uniforms, uniform);
                    uniform = (uniform + 256) % kUniformBytes;
                } else {
                    buffer->SetTexture(Stage::kFragment, 0, textures[texture++ % kTextures]);
                    buffer->SetSampler(Stage::kFragment, 0, shared_sampler);
                }
                ASSERT_TRUE(buffer->DrawIndexed(Primitive::kTriangle, 3, false, indices, 0, 1, 0, 0));
            }
            buffer->EndRenderPass();
        }
        ASSERT_TRUE(buffer->Commit());
        const auto recorded = std::chrono::steady_clock::now();
        buffer->WaitUntilCompleted();
        const std::optional<EncodeThreadCost> thread = TakeEncodeThreadCost();
        if (frame < kWarmFrames) continue;
        record_us.push_back(std::chrono::duration<double, std::micro>(recorded - start).count());
        replay_us.push_back(thread ? static_cast<double>(thread->replay_ns) / 1e3 : 0.0);
    }
    const auto median = [](std::vector<double> values) {
        const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
        std::nth_element(values.begin(), middle, values.end());
        return values[values.size() / 2];
    };
    const double draws = kPasses * kDrawsPerPass;
    const double record = median(record_us);
    const double replay = median(replay_us);
    std::printf(
        "[encode-bench] %s: %.0f draws, this thread %.0f us/frame (%.1f ns/draw), "
        "encode thread %.0f us/frame (%.1f ns/draw)\n",
        EncodesOnWorker() ? "encode thread" : "direct", draws, record, record * 1e3 / draws, replay,
        replay * 1e3 / draws);
}

}
}
