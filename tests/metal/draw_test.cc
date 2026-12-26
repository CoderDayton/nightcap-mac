// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <cstring>
#include <thread>
#include <vector>

#include "../air/assembly.h"
#include "command_fixture.h"
#include "metal/bindings.h"
#include "metal/recorder.h"
#include "metal/render_scale.h"
#include "nightcap/metal/upscale.h"
#include "test_shaders.h"

namespace nightcap::metal {
namespace {

using air::Stage;

constexpr std::uint64_t kVertexFormatFloat4 = 31;
constexpr std::uint32_t kSize = 16;

struct Vertex {
    float position[4];
    float varying[4];
};

struct Pixel {
    int r, g, b, a;
    bool operator==(const Pixel&) const = default;
};
std::ostream& operator<<(std::ostream& out, const Pixel& p) {
    return out << "(" << p.r << ", " << p.g << ", " << p.b << ", " << p.a << ")";
}
constexpr Pixel kBlack{0, 0, 0, 255};
constexpr Pixel kWhite{255, 255, 255, 255};

struct Wrapped {
    std::shared_ptr<Buffer> buffer;
    std::shared_ptr<Texture> texture;
    std::shared_ptr<Sampler> sampler;
    std::shared_ptr<RenderPipeline> pipeline;
};

struct HandleCounts {
    std::atomic<int> retained{0};
    std::atomic<int> released{0};
    std::atomic<int> looked_up{0};
    std::atomic<int> looked_up_by_test{0};
};
HandleCounts g_handles;
thread_local bool t_test_thread = false;

void Looked() {
    ++g_handles.looked_up;
    if (t_test_thread) ++g_handles.looked_up_by_test;
}
const std::shared_ptr<Buffer>& WrappedBuffer(void* handle, std::shared_ptr<Buffer>&) {
    Looked();
    return static_cast<Wrapped*>(handle)->buffer;
}
const std::shared_ptr<Texture>& WrappedTexture(void* handle, std::shared_ptr<Texture>&) {
    Looked();
    return static_cast<Wrapped*>(handle)->texture;
}
const std::shared_ptr<Texture>& WrappedShown(void* handle, std::shared_ptr<Texture>& keep) {
    Looked();
    keep = static_cast<Wrapped*>(handle)->texture;
    return keep;
}
const std::shared_ptr<Sampler>& WrappedSampler(void* handle, std::shared_ptr<Sampler>&) {
    Looked();
    return static_cast<Wrapped*>(handle)->sampler;
}
const std::shared_ptr<RenderPipeline>& WrappedPipeline(void* handle, std::shared_ptr<RenderPipeline>&) {
    Looked();
    return static_cast<Wrapped*>(handle)->pipeline;
}

struct CountedHandles {
    CountedHandles() {
        g_handles.retained = 0;
        g_handles.released = 0;
        g_handles.looked_up = 0;
        g_handles.looked_up_by_test = 0;
        t_test_thread = true;
        SetHandleHooks({[](void*) { ++g_handles.retained; }, [](void*) { ++g_handles.released; }});
    }
    ~CountedHandles() {
        SetHandleHooks({});
        t_test_thread = false;
    }
};

class MetalDrawTest : public MetalCommandTest {
protected:
    std::shared_ptr<Function> Shader(const char* text, Stage stage) {
        std::string error;
        const std::vector<std::byte> bitcode = air::Assemble(text, &error);
        EXPECT_FALSE(bitcode.empty()) << error;
        const auto library = Library::Create(device_, air::WrapMetallib("main0", stage, bitcode));
        EXPECT_TRUE(library) << (library ? "" : library.error().message);
        return library ? (*library)->Find("main0") : nullptr;
    }

    // Vertices in buffer 0, as the test shaders read them.
    RenderPipelineDescriptor Describe(const char* fragment) {
        RenderPipelineDescriptor descriptor;
        descriptor.vertex = Shader(kVertexShader, Stage::kVertex);
        descriptor.fragment = Shader(fragment, Stage::kFragment);
        descriptor.colors[0].pixel_format = kRGBA8Unorm;
        descriptor.attributes[0] = {kVertexFormatFloat4, offsetof(Vertex, position), 0};
        descriptor.attributes[1] = {kVertexFormatFloat4, offsetof(Vertex, varying), 0};
        descriptor.layouts[0].stride = sizeof(Vertex);
        return descriptor;
    }

    std::shared_ptr<RenderPipeline> Pipeline(const RenderPipelineDescriptor& descriptor) {
        auto pipeline = RenderPipeline::Create(device_, descriptor);
        EXPECT_TRUE(pipeline) << (pipeline ? "" : pipeline.error().message);
        return pipeline ? std::shared_ptr<RenderPipeline>(std::move(*pipeline)) : nullptr;
    }

    template <typename T>
    std::shared_ptr<Buffer> Holding(const std::vector<T>& values) {
        auto buffer = Shared(values.size() * sizeof(T));
        if (buffer != nullptr) std::memcpy(buffer->contents(), values.data(), values.size() * sizeof(T));
        return buffer;
    }

    // One triangle that covers the whole target.
    std::shared_ptr<Buffer> Covering(std::array<float, 4> varying = {1, 1, 1, 1}, float z = 0.5F) {
        const auto [r, g, b, a] = varying;
        return Holding<Vertex>(
            {{{-1, 1, z, 1}, {r, g, b, a}}, {{3, 1, z, 1}, {r, g, b, a}}, {{-1, -3, z, 1}, {r, g, b, a}}});
    }

    // What the test shaders need besides their vertices: no offset, no tint.
    void BindUniforms(CommandBuffer& buffer) {
        buffer.SetBuffer(Stage::kVertex, 1, Holding<float>({0, 0, 0, 0}), 0);
        buffer.SetBuffer(Stage::kFragment, 0, Holding<float>({1, 1, 1, 1}), 0);
    }

    // Row 0 is the top, as Metal has it.
    std::vector<Pixel> Read(const std::shared_ptr<Texture>& texture, std::uint32_t size = kSize,
                            std::uint32_t level = 0) {
        auto pixels = Shared(std::uint64_t{size} * size * 4);
        auto buffer = NewBuffer();
        TextureRegion region = Whole(size);
        region.level = level;
        const Result<void> copied = buffer->CopyTextureToBuffer(texture, region, pixels, 0, 0);
        EXPECT_TRUE(copied) << (copied ? "" : copied.error().message);
        Run(*buffer);
        std::vector<Pixel> out;
        const auto* bytes = static_cast<const std::uint8_t*>(pixels->contents());
        for (std::size_t i = 0; i < std::size_t{size} * size; ++i) {
            out.push_back({bytes[i * 4], bytes[i * 4 + 1], bytes[i * 4 + 2], bytes[i * 4 + 3]});
        }
        return out;
    }

    static std::size_t At(std::uint32_t x, std::uint32_t y) { return std::size_t{y} * kSize + x; }

    void DrawBandsThroughHandles() {
        auto target = Target(kRGBA8Unorm, kSize);
        auto red = Target(kRGBA8Unorm, 2);
        auto green = Target(kRGBA8Unorm, 2);
        auto pipeline = Pipeline(Describe(kTextureFragmentShader));
        auto made = Sampler::Create(device_, {});
        ASSERT_TRUE(target && red && green && pipeline && made);
        const auto vertices = Holding<Vertex>(
            {{{-1, 1, 0, 1}, {0, 0, 0, 0}}, {{3, 1, 0, 1}, {2, 0, 0, 0}}, {{-1, -3, 0, 1}, {0, 2, 0, 0}}});
        Wrapped first{vertices, red, std::move(*made), pipeline};
        Wrapped second{nullptr, green, nullptr, nullptr};
        Wrapped indices{Holding<std::uint16_t>({0, 1, 2, 0}), nullptr, nullptr, nullptr};
        const auto uniforms = Holding<float>({0, 0, 0, 0});
        auto buffer = NewBuffer();
        ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(red, {1, 0, 0, 1})));
        buffer->EndRenderPass();
        ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(green, {0, 1, 0, 1})));
        buffer->EndRenderPass();
        ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
        buffer->SetRenderPipeline(&first, WrappedPipeline);
        const std::uint32_t band = kSize / 4;
        for (std::uint32_t i = 0; i < 4; ++i) {
            buffer->SetBuffer(Stage::kVertex, 0, &first, WrappedBuffer, 0);
            buffer->SetBuffer(Stage::kVertex, 1, uniforms, 0);
            if (i == 1) {
                buffer->SetTexture(Stage::kFragment, 0, green);
            } else if (i == 2) {
                buffer->SetTexture(Stage::kFragment, 0, &second, WrappedShown);
            } else {
                if (i == 3) buffer->SetTexture(Stage::kFragment, 0, &second, WrappedShown);
                buffer->SetTexture(Stage::kFragment, 0, &first, WrappedTexture);
            }
            buffer->SetSampler(Stage::kFragment, 0, &first, WrappedSampler);
            buffer->SetScissor(0, i * band, kSize, band);
            const Result<void> drawn =
                buffer->DrawIndexed(Primitive::kTriangle, 3, false, &indices, WrappedBuffer, 0, 1, 0, 0);
            ASSERT_TRUE(drawn) << drawn.error().message;
        }
        buffer->EndRenderPass();
        Run(*buffer);

        const std::vector<Pixel> pixels = Read(target);
        const Pixel kRed{255, 0, 0, 255};
        const Pixel kGreen{0, 255, 0, 255};
        EXPECT_EQ(pixels[At(1, 0)], kRed);
        EXPECT_EQ(pixels[At(1, band)], kGreen);
        EXPECT_EQ(pixels[At(1, 2 * band)], kGreen);
        EXPECT_EQ(pixels[At(1, 3 * band)], kRed);
    }
};

TEST_F(MetalDrawTest, DrawsWithVertexColoursAndBuffersBoundAtOffsets) {
    auto target = Target(kRGBA8Unorm, kSize);
    auto pipeline = Pipeline(Describe(kTintFragmentShader));
    auto buffer = NewBuffer();
    ASSERT_TRUE(target && pipeline && buffer);
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
    buffer->SetRenderPipeline(pipeline);
    buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
    // The first float4 of each would move the triangle away and tint it blue.
    buffer->SetBuffer(Stage::kVertex, 1, Holding<float>({9, 9, 0, 0, 0, 0, 0, 0}), 16);
    buffer->SetBuffer(Stage::kFragment, 0, Holding<float>({0, 0, 1, 1, 1, 0.5F, 0.25F, 1}), 0);
    buffer->SetBufferOffset(Stage::kFragment, 0, 16);
    const Result<void> drawn = buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0);
    ASSERT_TRUE(drawn) << drawn.error().message;
    buffer->EndRenderPass();
    Run(*buffer);

    const std::vector<Pixel> pixels = Read(target);
    for (const std::size_t at : {At(0, 0), At(kSize - 1, kSize - 1)}) {
        EXPECT_EQ(pixels[at].r, 255);
        EXPECT_NEAR(pixels[at].g, 128, 1);
        EXPECT_NEAR(pixels[at].b, 64, 1);
    }
}

TEST_F(MetalDrawTest, ClipSpaceWindingAndCullingAreMetals) {
    auto target = Target(kRGBA8Unorm, kSize);
    auto pipeline = Pipeline(Describe(kTintFragmentShader));
    ASSERT_TRUE(target && pipeline);
    // The top left half, clockwise as seen: +y is up in Metal's clip space.
    const auto half =
        Holding<Vertex>({{{-1, 1, 0, 1}, {1, 1, 1, 1}}, {{1, 1, 0, 1}, {1, 1, 1, 1}}, {{-1, -1, 0, 1}, {1, 1, 1, 1}}});
    // MTLCullModeBack is 2; MTLWindingCounterClockwise is 1, clockwise the default.
    for (const std::uint64_t winding : {std::uint64_t{0}, std::uint64_t{1}}) {
        auto buffer = NewBuffer();
        ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
        buffer->SetRenderPipeline(pipeline);
        buffer->SetBuffer(Stage::kVertex, 0, half, 0);
        BindUniforms(*buffer);
        buffer->SetCullMode(2);
        buffer->SetFrontFacing(winding);
        ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
        buffer->EndRenderPass();
        Run(*buffer);
        const std::vector<Pixel> pixels = Read(target);
        EXPECT_EQ(pixels[At(2, 2)], winding == 0 ? kWhite : kBlack) << winding;
        EXPECT_EQ(pixels[At(kSize - 3, kSize - 3)], kBlack) << winding;
    }
}

TEST_F(MetalDrawTest, SamplesATextureWithItsOriginAtTheTopLeft) {
    auto target = Target(kRGBA8Unorm, kSize);
    auto texture = Target(kRGBA8Unorm, 2);
    auto pipeline = Pipeline(Describe(kTextureFragmentShader));
    auto sampler = Sampler::Create(device_, {});
    ASSERT_TRUE(target && texture && pipeline && sampler);
    const auto texels = Holding<std::uint8_t>({255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255});
    // The varying is the texture coordinate: (0, 0) at the top left corner.
    const auto vertices =
        Holding<Vertex>({{{-1, 1, 0, 1}, {0, 0, 0, 0}}, {{3, 1, 0, 1}, {2, 0, 0, 0}}, {{-1, -3, 0, 1}, {0, 2, 0, 0}}});
    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer->CopyBufferToTexture(texels, 0, 0, texture, Whole(2)));
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
    buffer->SetRenderPipeline(pipeline);
    buffer->SetBuffer(Stage::kVertex, 0, vertices, 0);
    buffer->SetBuffer(Stage::kVertex, 1, Holding<float>({0, 0, 0, 0}), 0);
    buffer->SetTexture(Stage::kFragment, 0, texture);
    buffer->SetSampler(Stage::kFragment, 0, std::shared_ptr<Sampler>(std::move(*sampler)));
    const Result<void> drawn = buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0);
    ASSERT_TRUE(drawn) << drawn.error().message;
    buffer->EndRenderPass();
    Run(*buffer);

    const std::vector<Pixel> pixels = Read(target);
    EXPECT_EQ(pixels[At(1, 1)], (Pixel{255, 0, 0, 255}));
    EXPECT_EQ(pixels[At(kSize - 2, 1)], (Pixel{0, 255, 0, 255}));
    EXPECT_EQ(pixels[At(1, kSize - 2)], (Pixel{0, 0, 255, 255}));
    EXPECT_EQ(pixels[At(kSize - 2, kSize - 2)], kWhite);
}

TEST_F(MetalDrawTest, EachDrawSamplesTheTextureBoundForItWhenTexturesAlternate) {
    auto target = Target(kRGBA8Unorm, kSize);
    auto red = Target(kRGBA8Unorm, 2);
    auto green = Target(kRGBA8Unorm, 2);
    auto pipeline = Pipeline(Describe(kTextureFragmentShader));
    auto made = Sampler::Create(device_, {});
    ASSERT_TRUE(target && red && green && pipeline && made);
    const std::shared_ptr<Sampler> sampler(std::move(*made));
    const auto vertices =
        Holding<Vertex>({{{-1, 1, 0, 1}, {0, 0, 0, 0}}, {{3, 1, 0, 1}, {2, 0, 0, 0}}, {{-1, -3, 0, 1}, {0, 2, 0, 0}}});
    const auto uniforms = Holding<float>({0, 0, 0, 0});
    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(red, {1, 0, 0, 1})));
    buffer->EndRenderPass();
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(green, {0, 1, 0, 1})));
    buffer->EndRenderPass();
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
    buffer->SetRenderPipeline(pipeline);
    const std::uint32_t band = kSize / 4;
    const std::shared_ptr<Texture> order[] = {red, red, green, red};
    for (std::uint32_t i = 0; i < 4; ++i) {
        buffer->SetBuffer(Stage::kVertex, 0, vertices, 0);
        buffer->SetBuffer(Stage::kVertex, 1, uniforms, 0);
        buffer->SetTexture(Stage::kFragment, 0, order[i]);
        buffer->SetSampler(Stage::kFragment, 0, sampler);
        buffer->SetScissor(0, i * band, kSize, band);
        const Result<void> drawn = buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0);
        ASSERT_TRUE(drawn) << drawn.error().message;
    }
    buffer->EndRenderPass();
    Run(*buffer);

    const std::vector<Pixel> pixels = Read(target);
    const Pixel kRed{255, 0, 0, 255};
    const Pixel kGreen{0, 255, 0, 255};
    EXPECT_EQ(pixels[At(1, 0)], kRed);
    EXPECT_EQ(pixels[At(1, band)], kRed);
    EXPECT_EQ(pixels[At(1, 2 * band)], kGreen);
    EXPECT_EQ(pixels[At(1, 3 * band)], kRed);
}

TEST_F(MetalDrawTest, ADrawSamplingWhatAnEarlierPassDrewKeepsThePassesEarlierDraws) {
    auto target = Target(kRGBA8Unorm, kSize);
    auto texture = Target(kRGBA8Unorm, 2);
    auto tint = Pipeline(Describe(kTintFragmentShader));
    auto sampling = Pipeline(Describe(kTextureFragmentShader));
    auto sampler = Sampler::Create(device_, {});
    ASSERT_TRUE(target && texture && tint && sampling && sampler);
    const auto vertices =
        Holding<Vertex>({{{-1, 1, 0, 1}, {0, 0, 0, 0}}, {{3, 1, 0, 1}, {2, 0, 0, 0}}, {{-1, -3, 0, 1}, {0, 2, 0, 0}}});
    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(texture, {1, 0, 0, 1})));
    buffer->EndRenderPass();
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
    buffer->SetRenderPipeline(tint);
    buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
    BindUniforms(*buffer);
    ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->SetRenderPipeline(sampling);
    buffer->SetBuffer(Stage::kVertex, 0, vertices, 0);
    buffer->SetTexture(Stage::kFragment, 0, texture);
    buffer->SetSampler(Stage::kFragment, 0, std::shared_ptr<Sampler>(std::move(*sampler)));
    buffer->SetScissor(0, kSize / 2, kSize, kSize / 2);
    const Result<void> drawn = buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0);
    ASSERT_TRUE(drawn) << drawn.error().message;
    buffer->EndRenderPass();
    Run(*buffer);

    const std::vector<Pixel> pixels = Read(target);
    EXPECT_EQ(pixels[At(1, 1)], kWhite);
    EXPECT_EQ(pixels[At(kSize - 2, kSize / 2 - 1)], kWhite);
    EXPECT_EQ(pixels[At(1, kSize - 2)], (Pixel{255, 0, 0, 255}));
    EXPECT_EQ(pixels[At(kSize - 2, kSize / 2)], (Pixel{255, 0, 0, 255}));
}

TEST_F(MetalDrawTest, IndexedStripsScissorsAndDepthTests) {
    auto target = Target(kRGBA8Unorm, kSize);
    auto depth = Target(kDepth32Float, kSize);
    RenderPipelineDescriptor descriptor = Describe(kTintFragmentShader);
    descriptor.depth_format = kDepth32Float;
    auto pipeline = Pipeline(descriptor);
    ASSERT_TRUE(target && depth && pipeline);
    // A strip over the whole target at depth 0.25, then one at 0.75.
    const auto corners = [](float z, float red) {
        return std::vector<Vertex>{
            {{-1, 1, z, 1}, {red, 1, 1, 1}},
            {{1, 1, z, 1}, {red, 1, 1, 1}},
            {{-1, -1, z, 1}, {red, 1, 1, 1}},
            {{1, -1, z, 1}, {red, 1, 1, 1}}};
    };
    std::vector<Vertex> both = corners(0.25F, 1);
    const std::vector<Vertex> far = corners(0.75F, 0);
    both.insert(both.end(), far.begin(), far.end());
    const auto vertices = Holding(both);
    // Index 0 goes unused: the draws start two bytes in.
    const auto indices = Holding<std::uint16_t>({9, 0, 1, 2, 3});
    auto less = std::make_shared<DepthStencil>();
    less->depth_compare = 1;
    less->depth_write = true;

    RenderPass pass = ClearPass(target, {0, 0, 0, 1});
    pass.depth.texture = depth;
    pass.depth.load = LoadAction::kClear;
    pass.depth.clear[0] = 0.5;
    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer->BeginRenderPass(pass));
    buffer->SetRenderPipeline(pipeline);
    buffer->SetDepthStencil(less);
    buffer->SetBuffer(Stage::kVertex, 0, vertices, 0);
    BindUniforms(*buffer);
    buffer->SetScissor(0, 0, kSize / 2, kSize);
    ASSERT_TRUE(buffer->DrawIndexed(Primitive::kTriangleStrip, 4, false, indices, 2, 1, 0, 0));
    // Behind what the pass cleared the depth to: nothing is drawn.
    buffer->SetScissor(0, 0, kSize, kSize);
    ASSERT_TRUE(buffer->DrawIndexed(Primitive::kTriangleStrip, 4, false, indices, 2, 1, 4, 0));
    buffer->EndRenderPass();
    Run(*buffer);

    const std::vector<Pixel> pixels = Read(target);
    EXPECT_EQ(pixels[At(1, 1)], kWhite);
    EXPECT_EQ(pixels[At(kSize / 2 - 1, kSize - 1)], kWhite);
    EXPECT_EQ(pixels[At(kSize / 2, 1)], kBlack);
    EXPECT_EQ(pixels[At(kSize - 1, kSize - 1)], kBlack);
}

// The client keeps drawing in the units of the size it asked for; the half-size
// image gets the same picture, and a copy out resamples it back.
TEST_F(MetalDrawTest, ScaledTargetsTakeScissorsAndCopiesInTheClientsUnits) {
    NoteScreenSize(kSize, kSize);
    SetSceneRenderScale(50);
    TextureDescriptor asked;
    asked.pixel_format = kRGBA8Unorm;
    asked.width = asked.height = kSize;
    asked.usage = kTextureUsageShaderRead | kTextureUsageRenderTarget;
    asked.storage = StorageMode::kPrivate;
    auto made = Texture::Create(device_, asked);
    SetSceneRenderScale(100);
    ASSERT_TRUE(made) << made.error().message;
    const std::shared_ptr<Texture> scaled(std::move(*made));
    EXPECT_EQ(scaled->asked().width, kSize);
    EXPECT_EQ(scaled->descriptor().width, kSize / 2);
    EXPECT_TRUE(scaled->scaled());
    auto shown = Target(kRGBA8Unorm, kSize);
    auto pipeline = Pipeline(Describe(kTintFragmentShader));
    ASSERT_TRUE(shown && pipeline);
    EXPECT_FALSE(shown->scaled());
    const auto vertices = Holding(std::vector<Vertex>{
        {{-1, 1, 0.5F, 1}, {1, 1, 1, 1}},
        {{1, 1, 0.5F, 1}, {1, 1, 1, 1}},
        {{-1, -1, 0.5F, 1}, {1, 1, 1, 1}},
        {{1, -1, 0.5F, 1}, {1, 1, 1, 1}}});

    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(scaled, {0, 0, 0, 1})));
    buffer->SetRenderPipeline(pipeline);
    buffer->SetBuffer(Stage::kVertex, 0, vertices, 0);
    BindUniforms(*buffer);
    buffer->SetViewport({0, 0, kSize, kSize, 0, 1});
    buffer->SetScissor(0, 0, kSize / 2, kSize);
    ASSERT_TRUE(buffer->Draw(Primitive::kTriangleStrip, 0, 4, 1, 0));
    buffer->EndRenderPass();
    const Result<void> copied = buffer->CopyTextureToTexture(scaled, Whole(kSize), shown, {});
    ASSERT_TRUE(copied) << copied.error().message;
    Run(*buffer);

    const std::vector<Pixel> pixels = Read(shown);
    EXPECT_EQ(pixels[At(1, 1)], kWhite);
    EXPECT_EQ(pixels[At(kSize / 2 - 2, kSize - 1)], kWhite);
    EXPECT_EQ(pixels[At(kSize / 2 + 1, 1)], kBlack);
    EXPECT_EQ(pixels[At(kSize - 1, kSize - 1)], kBlack);
    // Its texels cannot follow the client's rows.
    auto bytes = Shared(kSize * kSize * 4);
    auto again = NewBuffer();
    EXPECT_FALSE(again->CopyTextureToBuffer(scaled, Whole(kSize), bytes, 0, kSize * 4));
}

// The client's shaders divide gl_FragCoord by the size it asked for, so a
// scaled pass hands them positions in that size: here, 16 drawn at 8.
TEST_F(MetalDrawTest, AScaledPassGivesShadersTheirPositionInTheClientsUnits) {
    NoteScreenSize(kSize, kSize);
    SetSceneRenderScale(50);
    TextureDescriptor asked;
    asked.pixel_format = kRGBA8Unorm;
    asked.width = asked.height = kSize;
    asked.usage = kTextureUsageShaderRead | kTextureUsageRenderTarget;
    asked.storage = StorageMode::kPrivate;
    auto made = Texture::Create(device_, asked);
    SetSceneRenderScale(100);
    ASSERT_TRUE(made) << made.error().message;
    const std::shared_ptr<Texture> scaled(std::move(*made));
    ASSERT_TRUE(scaled->scaled());
    auto whole = Target(kRGBA8Unorm, kSize);
    auto shown = Target(kRGBA8Unorm, kSize);
    auto pipeline = Pipeline(Describe(kPositionFragmentShader));
    ASSERT_TRUE(whole && shown && pipeline);
    const float inverse = 1.0F / kSize;

    auto buffer = NewBuffer();
    for (const std::shared_ptr<Texture>& target : {scaled, whole}) {
        ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
        buffer->SetRenderPipeline(pipeline);
        buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
        BindUniforms(*buffer);
        buffer->SetBuffer(Stage::kFragment, 0, Holding<float>({inverse, inverse, 0, 0}), 0);
        buffer->SetViewport({0, 0, kSize, kSize, 0, 1});
        ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
        buffer->EndRenderPass();
    }
    const Result<void> copied = buffer->CopyTextureToTexture(scaled, Whole(kSize), shown, {});
    ASSERT_TRUE(copied) << copied.error().message;
    Run(*buffer);

    // Drawn at 8, the last pixel's centre is 7.5: 15 / 16 of the way across, not 7.5 / 16.
    const std::vector<Pixel> scaled_pixels = Read(shown);
    EXPECT_GE(scaled_pixels[At(kSize - 1, kSize - 1)].r, 230);
    EXPECT_GE(scaled_pixels[At(kSize - 1, kSize - 1)].g, 230);
    EXPECT_LE(scaled_pixels[At(0, 0)].r, 20);
    // At full size the last centre is 15.5.
    const std::vector<Pixel> whole_pixels = Read(whole);
    EXPECT_NEAR(whole_pixels[At(kSize - 1, 0)].r, 247, 2);
    EXPECT_NEAR(whole_pixels[At(0, kSize - 1)].g, 247, 2);
    EXPECT_NEAR(whole_pixels[At(0, 0)].r, 8, 2);
}

// texelFetch(t, ivec2(gl_FragCoord.xy)) and textureSize(t) on an image made
// smaller: both stay in the client's units.
TEST_F(MetalDrawTest, AScaledTexturesWholeTexelsAndSizeAreInTheClientsUnits) {
    NoteScreenSize(kSize, kSize);
    SetSceneRenderScale(50);
    TextureDescriptor asked;
    asked.pixel_format = kRGBA8Unorm;
    asked.width = asked.height = kSize;
    asked.usage = kTextureUsageShaderRead | kTextureUsageRenderTarget;
    asked.storage = StorageMode::kPrivate;
    auto made = Texture::Create(device_, asked);
    SetSceneRenderScale(100);
    ASSERT_TRUE(made) << made.error().message;
    const std::shared_ptr<Texture> scaled(std::move(*made));
    ASSERT_TRUE(scaled->scaled());
    auto whole = Target(kRGBA8Unorm, kSize);
    auto position = Pipeline(Describe(kPositionFragmentShader));
    auto texel = Pipeline(Describe(kTexelFragmentShader));
    ASSERT_TRUE(whole && position && texel);
    const float inverse = 1.0F / kSize;

    auto buffer = NewBuffer();
    // Red = x / 16 in the client's units, in an image made 8 wide.
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(scaled, {0, 0, 0, 1})));
    buffer->SetRenderPipeline(position);
    buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
    BindUniforms(*buffer);
    buffer->SetBuffer(Stage::kFragment, 0, Holding<float>({inverse, inverse, 0, 0}), 0);
    buffer->SetViewport({0, 0, kSize, kSize, 0, 1});
    ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->EndRenderPass();
    // Read back texel by texel at full size.
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(whole, {0, 0, 0, 1})));
    buffer->SetRenderPipeline(texel);
    buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
    BindUniforms(*buffer);
    buffer->SetTexture(Stage::kFragment, 0, scaled);
    buffer->SetViewport({0, 0, kSize, kSize, 0, 1});
    ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->EndRenderPass();
    Run(*buffer);

    const std::vector<Pixel> pixels = Read(whole);
    // Pixel 15 reads made texel 7, whose centre was 15 of 16: not texel 15, past the image's edge.
    EXPECT_NEAR(pixels[At(kSize - 1, 0)].r, 239, 3);
    EXPECT_NEAR(pixels[At(kSize / 2, 0)].r, 143, 3);
    EXPECT_NEAR(pixels[At(0, 0)].r, 16, 3);
    // Its width is 16, not 8.
    EXPECT_NEAR(pixels[At(3, 3)].g, 128, 2);
}

// A screen 16 x 12 at 50% is made 8 x 8: its sides shrink by different
// amounts, and each keeps its own in the client's units.
TEST_F(MetalDrawTest, AScaledTexturesSidesEachKeepTheirOwnScale) {
    constexpr std::uint32_t kTall = 12;
    NoteScreenSize(kSize, kTall);
    SetSceneRenderScale(50);
    TextureDescriptor asked;
    asked.pixel_format = kRGBA8Unorm;
    asked.width = kSize;
    asked.height = kTall;
    asked.usage = kTextureUsageShaderRead | kTextureUsageRenderTarget;
    asked.storage = StorageMode::kPrivate;
    auto made = Texture::Create(device_, asked);
    SetSceneRenderScale(100);
    ASSERT_TRUE(made) << made.error().message;
    const std::shared_ptr<Texture> scaled(std::move(*made));
    ASSERT_TRUE(scaled->scaled());
    ASSERT_EQ(scaled->descriptor().width, 8U);
    ASSERT_EQ(scaled->descriptor().height, 8U);
    auto whole = Target(kRGBA8Unorm, kSize);
    auto position = Pipeline(Describe(kPositionFragmentShader));
    auto texel = Pipeline(Describe(kTexelHeightFragmentShader));
    ASSERT_TRUE(whole && position && texel);

    auto buffer = NewBuffer();
    // Green = y / 12 in the client's units.
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(scaled, {0, 0, 0, 1})));
    buffer->SetRenderPipeline(position);
    buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
    BindUniforms(*buffer);
    buffer->SetBuffer(Stage::kFragment, 0, Holding<float>({1.0F / kSize, 1.0F / kTall, 0, 0}), 0);
    buffer->SetViewport({0, 0, kSize, kTall, 0, 1});
    ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->EndRenderPass();
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(whole, {0, 0, 0, 1})));
    buffer->SetRenderPipeline(texel);
    buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
    BindUniforms(*buffer);
    buffer->SetTexture(Stage::kFragment, 0, scaled);
    buffer->SetViewport({0, 0, kSize, kTall, 0, 1});
    ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->EndRenderPass();
    Run(*buffer);

    const std::vector<Pixel> pixels = Read(whole);
    // Its height is 12, not 16.
    EXPECT_NEAR(pixels[At(3, 3)].b, 96, 2);
    // Row 11 reads made row 7, whose centre was 11.25 of 12: not row 5.
    EXPECT_NEAR(pixels[At(3, kTall - 1)].g, 239, 3);
}

TEST_F(MetalDrawTest, RefusesDrawsAndPipelinesThatCannotWork) {
    auto target = Target(kRGBA8Unorm, kSize);
    const RenderPipelineDescriptor good = Describe(kTintFragmentShader);
    auto pipeline = Pipeline(good);
    ASSERT_TRUE(target && pipeline);

    RenderPipelineDescriptor bad = good;
    bad.vertex = good.fragment;
    EXPECT_FALSE(RenderPipeline::Create(device_, bad));
    bad = good;
    bad.fragment = good.vertex;
    EXPECT_FALSE(RenderPipeline::Create(device_, bad));
    bad = good;
    bad.attributes[1].format = 0;
    EXPECT_FALSE(RenderPipeline::Create(device_, bad));
    bad = good;
    bad.colors[0].pixel_format = kDepth32Float;
    EXPECT_FALSE(RenderPipeline::Create(device_, bad));
    bad = good;
    bad.sample_count = 3;
    EXPECT_FALSE(RenderPipeline::Create(device_, bad));
    EXPECT_FALSE(ComputePipeline::Create(device_, good.vertex));

    auto buffer = NewBuffer();
    EXPECT_FALSE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
    EXPECT_FALSE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->SetRenderPipeline(pipeline);
    EXPECT_FALSE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
    EXPECT_FALSE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    BindUniforms(*buffer);
    // A shader addresses its buffers in 32-bit words.
    buffer->SetBufferOffset(Stage::kFragment, 0, 2);
    EXPECT_FALSE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->SetBufferOffset(Stage::kFragment, 0, 0);
    EXPECT_FALSE(buffer->DrawIndexed(Primitive::kTriangle, 3, true, Holding<std::uint16_t>({0, 1, 2}), 0, 1, 0, 0));
    EXPECT_FALSE(buffer->Draw(static_cast<Primitive>(9), 0, 3, 1, 0));
    EXPECT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 0, 1, 0));
    // After every refusal the pass still draws.
    EXPECT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->EndRenderPass();
    Run(*buffer);
    EXPECT_EQ(Read(target)[At(3, 3)], kWhite);
}

TEST_F(MetalDrawTest, KernelsWriteBuffersForEachThreadOfTheGrid) {
    auto kernel = ComputePipeline::Create(device_, Shader(kKernelShader, Stage::kKernel));
    ASSERT_TRUE(kernel) << kernel.error().message;
    const std::shared_ptr<ComputePipeline> pipeline(std::move(*kernel));
    const auto out = Holding<std::uint32_t>(std::vector<std::uint32_t>(8, 0));
    const auto in = Holding<std::uint32_t>({7, 100});
    auto buffer = NewBuffer();
    ASSERT_TRUE(out && in && buffer);
    buffer->SetBuffer(Stage::kKernel, 0, out, 0);
    EXPECT_FALSE(buffer->Dispatch(pipeline, {2, 1, 1}, {4, 1, 1}));
    buffer->SetBuffer(Stage::kKernel, 1, in, 4);
    EXPECT_FALSE(buffer->Dispatch(nullptr, {2, 1, 1}, {4, 1, 1}));
    EXPECT_FALSE(buffer->Dispatch(pipeline, {2, 1, 1}, {0, 1, 1}));
    const Result<void> dispatched = buffer->Dispatch(pipeline, {2, 1, 1}, {4, 1, 1});
    ASSERT_TRUE(dispatched) << dispatched.error().message;
    // Two threads of a smaller threadgroup write the first two again.
    buffer->SetBufferOffset(Stage::kKernel, 1, 0);
    ASSERT_TRUE(buffer->Dispatch(pipeline, {1, 1, 1}, {2, 1, 1}));
    EXPECT_TRUE(buffer->Dispatch(pipeline, {0, 1, 1}, {2, 1, 1}));
    Run(*buffer);

    const auto* words = static_cast<const std::uint32_t*>(out->contents());
    const std::vector<std::uint32_t> written(words, words + 8);
    EXPECT_EQ(written, (std::vector<std::uint32_t>{7, 8, 102, 103, 104, 105, 106, 107}));
}

TEST_F(MetalDrawTest, AMixWithAHugeColorIsExactAtBothEnds) {
    auto kernel = ComputePipeline::Create(device_, Shader(kMixKernelShader, Stage::kKernel));
    ASSERT_TRUE(kernel) << kernel.error().message;
    const std::shared_ptr<ComputePipeline> pipeline(std::move(*kernel));
    // An unfogged color under a huge fog color, then the reverse.
    for (const std::vector<float>& xya : {std::vector{2.0e7F, 0.3F, 1.0F}, std::vector{0.3F, 2.0e7F, 0.0F}}) {
        const auto out = Holding<float>({0.0F});
        const auto in = Holding(xya);
        auto buffer = NewBuffer();
        ASSERT_TRUE(out && in && buffer);
        buffer->SetBuffer(Stage::kKernel, 0, out, 0);
        buffer->SetBuffer(Stage::kKernel, 1, in, 0);
        const Result<void> dispatched = buffer->Dispatch(pipeline, {1, 1, 1}, {1, 1, 1});
        ASSERT_TRUE(dispatched) << dispatched.error().message;
        Run(*buffer);
        EXPECT_EQ(*static_cast<const float*>(out->contents()), 0.3F) << "a = " << xya[2];
    }
}

TEST_F(MetalDrawTest, KernelsWriteTexturesTheyMayWrite) {
    constexpr std::uint64_t kR32Uint = 53;
    auto kernel = ComputePipeline::Create(device_, Shader(kTextureKernelShader, Stage::kKernel));
    ASSERT_TRUE(kernel) << kernel.error().message;
    const std::shared_ptr<ComputePipeline> pipeline(std::move(*kernel));
    TextureDescriptor descriptor;
    descriptor.pixel_format = kR32Uint;
    descriptor.width = descriptor.height = 4;
    auto read_only = Texture::Create(device_, descriptor);
    descriptor.usage = kTextureUsageShaderRead | kTextureUsageShaderWrite;
    auto writable = Texture::Create(device_, descriptor);
    ASSERT_TRUE(read_only && writable);
    const std::shared_ptr<Texture> texture(std::move(*writable));
    const auto words = Shared(4 * 4 * 4);

    auto buffer = NewBuffer();
    buffer->SetTexture(Stage::kKernel, 0, std::shared_ptr<Texture>(std::move(*read_only)));
    EXPECT_FALSE(buffer->Dispatch(pipeline, {4, 4, 1}, {1, 1, 1}));
    buffer->SetTexture(Stage::kKernel, 0, texture);
    const Result<void> dispatched = buffer->Dispatch(pipeline, {2, 2, 1}, {2, 2, 1});
    ASSERT_TRUE(dispatched) << dispatched.error().message;
    ASSERT_TRUE(buffer->CopyTextureToBuffer(texture, {0, 0, {0, 0, 0}, {4, 4, 1}}, words, 0, 0));
    // A compute encoder starts with nothing bound.
    buffer->ResetKernelBindings();
    EXPECT_FALSE(buffer->Dispatch(pipeline, {1, 1, 1}, {1, 1, 1}));
    Run(*buffer);

    const auto* written = static_cast<const std::uint32_t*>(words->contents());
    for (std::uint32_t y = 0; y < 4; ++y) {
        for (std::uint32_t x = 0; x < 4; ++x) EXPECT_EQ(written[y * 4 + x], 10 * y + x) << x << "," << y;
    }
}

TEST_F(MetalDrawTest, AWarmedPipelineIsMadeBeforeItsFirstDrawAndDrawsTheSame) {
    auto target = Target(kRGBA8Unorm, kSize);
    auto pipeline = Pipeline(Describe(kTintFragmentShader));
    auto buffer = NewBuffer();
    ASSERT_TRUE(target && pipeline && buffer);
    EXPECT_FALSE(pipeline->Made({}));
    RenderPipeline::Warm(pipeline);
    RenderPipeline::AwaitWarmed();
    EXPECT_TRUE(pipeline->Made({}));
    EXPECT_FALSE(pipeline->Made({Primitive::kLine}));

    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
    buffer->SetRenderPipeline(pipeline);
    buffer->SetBuffer(Stage::kVertex, 0, Covering({0, 1, 0, 1}), 0);
    BindUniforms(*buffer);
    const Result<void> drawn = buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0);
    ASSERT_TRUE(drawn) << drawn.error().message;
    buffer->EndRenderPass();
    Run(*buffer);
    const Pixel kGreen{0, 255, 0, 255};
    EXPECT_EQ(Read(target)[At(kSize / 2, kSize / 2)], kGreen);
}

TEST_F(MetalDrawTest, VariantsMadeAtOnceFromManyThreadsAreEachMadeOnce) {
    auto pipeline = Pipeline(Describe(kTintFragmentShader));
    ASSERT_TRUE(pipeline);
    std::array<VkPipeline, 8> got{};
    std::vector<std::thread> threads;
    for (std::size_t i = 0; i < got.size(); ++i) {
        threads.emplace_back([&, i] {
            const auto made = pipeline->Get(i % 2 == 0 ? RenderVariant{} : RenderVariant{Primitive::kLine});
            got[i] = made ? *made : VK_NULL_HANDLE;
        });
    }
    for (std::thread& thread : threads) thread.join();
    for (std::size_t i = 0; i < got.size(); ++i) {
        ASSERT_NE(got[i], VK_NULL_HANDLE) << i;
        EXPECT_EQ(got[i], got[i % 2]) << i;
    }
    EXPECT_NE(got[0], got[1]);
}

TEST_F(MetalDrawTest, BlendsIntoWhatIsThere) {
    auto target = Target(kRGBA8Unorm, kSize);
    RenderPipelineDescriptor descriptor = Describe(kTintFragmentShader);
    // MTLBlendFactorOne into One: the colours add.
    descriptor.colors[0].blending = true;
    descriptor.colors[0].destination_rgb = 1;
    // Blue is masked out: MTLColorWriteMaskBlue is 2.
    descriptor.colors[0].write_mask = 0xF & ~std::uint64_t{2};
    auto pipeline = Pipeline(descriptor);
    ASSERT_TRUE(target && pipeline);
    descriptor.colors[0].source_rgb = 15;
    EXPECT_FALSE(RenderPipeline::Create(device_, descriptor));
    descriptor.colors[0].source_rgb = 1;
    descriptor.colors[0].alpha_operation = 9;
    EXPECT_FALSE(RenderPipeline::Create(device_, descriptor));

    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0.25, 0, 0, 1})));
    buffer->SetRenderPipeline(pipeline);
    buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
    buffer->SetBuffer(Stage::kVertex, 1, Holding<float>({0, 0, 0, 0}), 0);
    buffer->SetBuffer(Stage::kFragment, 0, Holding<float>({0.5F, 0.5F, 1, 1}), 0);
    ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->EndRenderPass();
    Run(*buffer);
    const Pixel pixel = Read(target)[At(5, 5)];
    EXPECT_NEAR(pixel.r, 191, 1);
    EXPECT_NEAR(pixel.g, 128, 1);
    EXPECT_EQ(pixel.b, 0);
}

TEST_F(MetalDrawTest, StencilsLimitLaterDraws) {
    constexpr std::uint64_t kDepth32FloatStencil8 = 260;
    auto target = Target(kRGBA8Unorm, kSize);
    auto depth = Target(kDepth32FloatStencil8, kSize);
    RenderPipelineDescriptor descriptor = Describe(kTintFragmentShader);
    descriptor.depth_format = descriptor.stencil_format = kDepth32FloatStencil8;
    auto pipeline = Pipeline(descriptor);
    ASSERT_TRUE(target && depth && pipeline);
    // MTLStencilOperationReplace is 2, MTLCompareFunctionEqual 2, Always 7.
    auto mark = std::make_shared<DepthStencil>();
    mark->front = mark->back = StencilFace{7, 0, 0, 2};
    auto match = std::make_shared<DepthStencil>();
    match->front = match->back = StencilFace{2, 0, 0, 0};

    RenderPass pass = ClearPass(target, {0, 0, 0, 1});
    pass.depth.texture = pass.stencil.texture = depth;
    pass.depth.load = pass.stencil.load = LoadAction::kClear;
    pass.depth.clear[0] = 1.0;
    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer->BeginRenderPass(pass));
    buffer->SetRenderPipeline(pipeline);
    buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
    BindUniforms(*buffer);
    buffer->SetStencilReference(5);
    buffer->SetDepthStencil(mark);
    buffer->SetScissor(0, 0, kSize / 2, kSize);
    ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    // Red, wherever the first draw left its 5.
    buffer->SetDepthStencil(match);
    buffer->SetScissor(0, 0, kSize, kSize);
    buffer->SetBuffer(Stage::kFragment, 0, Holding<float>({1, 0, 0, 1}), 0);
    const Result<void> drawn = buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0);
    ASSERT_TRUE(drawn) << drawn.error().message;
    buffer->EndRenderPass();
    Run(*buffer);

    const std::vector<Pixel> pixels = Read(target);
    EXPECT_EQ(pixels[At(2, 8)], (Pixel{255, 0, 0, 255}));
    EXPECT_EQ(pixels[At(kSize - 2, 8)], kBlack);
}

TEST_F(MetalDrawTest, DrawsEveryPrimitiveAndRasterState) {
    auto target = Target(kRGBA8Unorm, kSize);
    auto pipeline = Pipeline(Describe(kTintFragmentShader));
    ASSERT_TRUE(target && pipeline);
    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
    buffer->SetRenderPipeline(pipeline);
    // The middle row, left to right, as two points or one line.
    buffer->SetBuffer(Stage::kVertex, 0,
                      Holding<Vertex>({{{-1, 0.0625F, 0, 1}, {1, 1, 1, 1}}, {{1, 0.0625F, 0, 1}, {1, 1, 1, 1}}}), 0);
    BindUniforms(*buffer);
    for (const Primitive primitive : {Primitive::kPoint, Primitive::kLine, Primitive::kLineStrip}) {
        const Result<void> drawn = buffer->Draw(primitive, 0, 2, 1, 0);
        EXPECT_TRUE(drawn) << static_cast<int>(primitive) << ": " << (drawn ? "" : drawn.error().message);
    }
    // Outlines only, with clamped depth and a bias: the triangle's inside stays clear.
    buffer->SetBuffer(Stage::kVertex, 0,
                      Holding<Vertex>(
                          {{{-0.8125F, 0.8125F, 2, 1}, {1, 0, 0, 1}},
                           {{0.8125F, 0.8125F, 2, 1}, {1, 0, 0, 1}},
                           {{-0.8125F, -0.8125F, 2, 1}, {1, 0, 0, 1}}}),
                      0);
    buffer->SetWireframe(true);
    buffer->SetDepthClamp(true);
    buffer->SetDepthBias(1.0F, 1.0F, 0.5F);
    buffer->SetViewport({0, 0, kSize, kSize, 0, 1});
    const Result<void> outlined = buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0);
    EXPECT_TRUE(outlined) << (outlined ? "" : outlined.error().message);
    buffer->EndRenderPass();
    Run(*buffer);

    const std::vector<Pixel> pixels = Read(target);
    EXPECT_EQ(pixels[At(3, kSize / 2 - 1)], kWhite);
    EXPECT_EQ(pixels[At(kSize / 2, 1)], (Pixel{255, 0, 0, 255}));
    EXPECT_EQ(pixels[At(4, 4)], kBlack);
}

TEST_F(MetalDrawTest, ManyDrawsOutgrowOneDescriptorPool) {
    auto target = Target(kRGBA8Unorm, kSize);
    auto pipeline = Pipeline(Describe(kTintFragmentShader));
    ASSERT_TRUE(target && pipeline);
    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
    buffer->SetRenderPipeline(pipeline);
    buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
    buffer->SetBuffer(Stage::kVertex, 1, Holding<float>({0, 0, 0, 0}), 0);
    for (std::size_t i = 0; i < 1000; ++i) {
        buffer->SetBuffer(Stage::kFragment, 0,
                          Holding<float>({i % 2 == 0 ? 1.0F : 0.0F, i % 2 == 0 ? 0.0F : 1.0F, 0, 1}), 0);
        ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0)) << i;
    }
    buffer->EndRenderPass();
    Run(*buffer);
    EXPECT_EQ(Read(target)[At(3, 3)], (Pixel{0, 255, 0, 255}));
}

TEST_F(MetalDrawTest, BindingResourcesAgainDrawsWithThem) {
    auto target = Target(kRGBA8Unorm, kSize);
    auto pipeline = Pipeline(Describe(kTintFragmentShader));
    ASSERT_TRUE(target && pipeline);
    const auto red = Holding<float>({1, 0, 0, 1});
    const auto green = Holding<float>({0, 1, 0, 1});
    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
    buffer->SetRenderPipeline(pipeline);
    buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
    buffer->SetBuffer(Stage::kVertex, 1, Holding<float>({0, 0, 0, 0}), 0);
    buffer->SetBuffer(Stage::kFragment, 0, red, 0);
    ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->SetScissor(kSize / 2, 0, kSize / 2, kSize);
    buffer->SetBuffer(Stage::kFragment, 0, green, 0);
    ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->SetScissor(kSize / 2, 0, kSize / 2, kSize / 2);
    buffer->SetBuffer(Stage::kFragment, 0, red, 0);
    ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->EndRenderPass();
    Run(*buffer);

    const std::vector<Pixel> pixels = Read(target);
    EXPECT_EQ(pixels[At(2, 2)], (Pixel{255, 0, 0, 255}));
    EXPECT_EQ(pixels[At(kSize - 2, kSize - 2)], (Pixel{0, 255, 0, 255}));
    EXPECT_EQ(pixels[At(kSize - 2, 2)], (Pixel{255, 0, 0, 255}));
}

TEST_F(MetalDrawTest, ASlotThePipelineDoesNotReadLeavesItsSetsAlone) {
    auto target = Target(kRGBA8Unorm, kSize);
    auto pipeline = Pipeline(Describe(kTintFragmentShader));
    ASSERT_TRUE(target && pipeline);
    const auto encode = [&](bool touch_unread) {
        auto buffer = NewBuffer();
        EXPECT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
        buffer->SetRenderPipeline(pipeline);
        buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
        BindUniforms(*buffer);
        EXPECT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
        if (touch_unread) {
            buffer->SetBuffer(Stage::kFragment, 5, Holding<float>({0, 0, 0, 0}), 0);
            buffer->SetBufferOffset(Stage::kVertex, 7, 16);
        }
        EXPECT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
        buffer->EndRenderPass();
        (void)EncodeTotalsNow().Take();
        Run(*buffer);
        const EncodeCounts counts = EncodeTotalsNow().Take();
        return std::array{counts.set_binds, counts.set_skipped, counts.pushes, counts.push_skipped};
    };
    EXPECT_EQ(encode(true), encode(false));
}

TEST_F(MetalDrawTest, ReadsAUniformBlockWhereverMetalPutsIt) {
    auto target = Target(kRGBA8Unorm, kSize);
    auto pipeline = Pipeline(Describe(kTintFragmentShader));
    ASSERT_TRUE(target && pipeline);
    ASSERT_EQ(pipeline->layout().uniforms.size(), 2U);
    // Red, then green where most GPUs cannot bind a uniform buffer, then blue in the buffer's last 16 bytes.
    std::vector<float> tints(68, 0.0F);
    const std::array<std::uint64_t, 3> offsets{0, 20, 256};
    for (std::size_t i = 0; i < offsets.size(); ++i) {
        tints[offsets[i] / 4 + i] = 1.0F;
        tints[offsets[i] / 4 + 3] = 1.0F;
    }
    const std::array<std::size_t, 6> rows{0, 2, 0, 1, 2, 0};
    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
    buffer->SetRenderPipeline(pipeline);
    buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
    buffer->SetBuffer(Stage::kVertex, 1, Holding<float>({0, 0, 0, 0}), 0);
    buffer->SetBuffer(Stage::kFragment, 0, Holding(tints), 0);
    for (std::uint32_t row = 0; row < rows.size(); ++row) {
        // As the client does: a pipeline that was swapped for its plain one comes back.
        if (row == 4) buffer->SetRenderPipeline(pipeline);
        buffer->SetBufferOffset(Stage::kFragment, 0, offsets[rows[row]]);
        buffer->SetScissor(0, row, kSize, 1);
        const Result<void> drawn = buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0);
        ASSERT_TRUE(drawn) << drawn.error().message;
    }
    buffer->EndRenderPass();
    (void)EncodeTotalsNow().Take();
    Run(*buffer);
    const EncodeCounts counts = EncodeTotalsNow().Take();
    // Only the plain pipeline's draw pushes. Some AMD GPUs bind at any multiple of 4 and never need it.
    EXPECT_EQ(counts.pushes, offsets[1] % device_->capabilities().uniform_alignment == 0 ? 0U : 1U);
    EXPECT_EQ(counts.buffer_set_binds, 6U);

    const std::vector<Pixel> pixels = Read(target);
    const std::array<Pixel, 3> colors{Pixel{255, 0, 0, 255}, Pixel{0, 255, 0, 255}, Pixel{0, 0, 255, 255}};
    for (std::uint32_t row = 0; row < rows.size(); ++row) EXPECT_EQ(pixels[At(3, row)], colors[rows[row]]) << row;
}

TEST_F(MetalDrawTest, CountsOffsetPushesThatComeWithABufferSetBind) {
    auto target = Target(kRGBA8Unorm, kSize);
    auto uniform = Pipeline(Describe(kTintFragmentShader));
    ASSERT_TRUE(target && uniform);
    const auto plain = uniform->Plain();
    ASSERT_TRUE(plain) << plain.error().message;
    const std::shared_ptr<RenderPipeline> pipeline = *plain;
    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
    buffer->SetRenderPipeline(pipeline);
    buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
    buffer->SetBuffer(Stage::kVertex, 1, Holding<float>({0, 0, 0, 0}), 0);
    buffer->SetBuffer(Stage::kFragment, 0, Holding<float>({1, 0, 0, 1, 0, 1, 0, 1}), 0);
    ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->SetBufferOffset(Stage::kFragment, 0, 16);
    ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->SetBuffer(Stage::kFragment, 0, Holding<float>({0, 0, 1, 1}), 0);
    ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->EndRenderPass();
    (void)EncodeTotalsNow().Take();
    Run(*buffer);
    const EncodeCounts counts = EncodeTotalsNow().Take();
    EXPECT_EQ(counts.pushes, 3U);
    EXPECT_EQ(counts.buffer_set_binds, 2U);
    EXPECT_EQ(counts.pushes_with_buffer_set, 2U);
}

TEST_F(MetalDrawTest, ABindingMadeUnderAnotherPipelineIsUsedOnceAPipelineReadsIt) {
    auto target = Target(kRGBA8Unorm, kSize);
    auto tint = Pipeline(Describe(kTintFragmentShader));
    auto textured = Pipeline(Describe(kTextureFragmentShader));
    ASSERT_TRUE(target && tint && textured);
    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
    buffer->SetRenderPipeline(tint);
    buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
    buffer->SetBuffer(Stage::kVertex, 1, Holding<float>({0, 0, 0, 0}), 0);
    buffer->SetBuffer(Stage::kFragment, 0, Holding<float>({1, 0, 0, 1}), 0);
    ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->SetRenderPipeline(textured);
    buffer->SetBuffer(Stage::kFragment, 0, Holding<float>({0, 1, 0, 1}), 0);
    buffer->SetRenderPipeline(tint);
    ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->EndRenderPass();
    Run(*buffer);
    EXPECT_EQ(Read(target)[At(3, 3)], (Pixel{0, 255, 0, 255}));
}

TEST_F(MetalDrawTest, MipmapsAreFilteredDownFromTheTopLevel) {
    TextureDescriptor descriptor;
    descriptor.pixel_format = kRGBA8Unorm;
    descriptor.width = descriptor.height = 4;
    descriptor.mip_levels = 3;
    auto made = Texture::Create(device_, descriptor);
    ASSERT_TRUE(made) << made.error().message;
    const std::shared_ptr<Texture> texture(std::move(*made));
    // Left half red, right half blue: one texel of the smallest level is both.
    std::vector<std::uint8_t> texels;
    for (int i = 0; i < 16; ++i) {
        const bool left = i % 4 < 2;
        texels.insert(texels.end(),
                      {static_cast<std::uint8_t>(left ? 200 : 0), 0, static_cast<std::uint8_t>(left ? 0 : 100), 255});
    }
    auto buffer = NewBuffer();
    // Nothing to filter yet: Metal allows it, and nothing is recorded.
    EXPECT_TRUE(buffer->GenerateMipmaps(texture));
    EXPECT_EQ(texture->recorded_layout(), VK_IMAGE_LAYOUT_UNDEFINED);
    EXPECT_FALSE(buffer->GenerateMipmaps(nullptr));
    EXPECT_FALSE(buffer->GenerateMipmaps(Target(kDepth32Float, 4)));
    ASSERT_TRUE(buffer->CopyBufferToTexture(Holding(texels), 0, 0, texture, {0, 0, {0, 0, 0}, {4, 4, 1}}));
    const Result<void> generated = buffer->GenerateMipmaps(texture);
    ASSERT_TRUE(generated) << generated.error().message;
    Run(*buffer);

    const std::vector<Pixel> half = Read(texture, 2, 1);
    EXPECT_EQ(half[0], (Pixel{200, 0, 0, 255}));
    EXPECT_EQ(half[1], (Pixel{0, 0, 100, 255}));
    const std::vector<Pixel> smallest = Read(texture, 1, 2);
    EXPECT_NEAR(smallest[0].r, 100, 1);
    EXPECT_NEAR(smallest[0].b, 50, 1);
}

TEST_F(MetalDrawTest, CompressedLevelsCopyInWholeBlocks) {
    TextureDescriptor descriptor;
    descriptor.pixel_format = kPixelFormatBC1RGBA;
    descriptor.width = descriptor.height = 4;
    descriptor.mip_levels = 3;
    auto source = Texture::Create(device_, descriptor);
    auto target = Texture::Create(device_, descriptor);
    if (!source || !target) GTEST_SKIP() << "no BC textures";
    const std::shared_ptr<Texture> from(std::move(*source));
    const std::shared_ptr<Texture> to(std::move(*target));
    const std::vector<std::uint8_t> block(8, 0x55);
    auto buffer = NewBuffer();
    const TextureRegion smallest{2, 0, {0, 0, 0}, {4, 4, 1}};
    const Result<void> uploaded = buffer->CopyBufferToTexture(Holding(block), 0, 0, from, smallest);
    ASSERT_TRUE(uploaded) << uploaded.error().message;
    EXPECT_FALSE(buffer->CopyTextureToTexture(from, {2, 0, {0, 0, 0}, {8, 8, 1}}, to, {2, 0, {0, 0, 0}, {}}));
    const Result<void> copied = buffer->CopyTextureToTexture(from, smallest, to, {2, 0, {0, 0, 0}, {}});
    ASSERT_TRUE(copied) << copied.error().message;
    Run(*buffer);
}

TEST_F(MetalDrawTest, CopiesARegionBetweenTextures) {
    auto source = Target(kRGBA8Unorm, 4);
    auto target = Target(kRGBA8Unorm, kSize);
    ASSERT_TRUE(source && target);
    std::vector<std::uint8_t> texels;
    for (std::uint8_t i = 0; i < 16; ++i) texels.insert(texels.end(), {i, 0, 0, 255});
    auto buffer = NewBuffer();
    const TextureRegion middle{0, 0, {1, 1, 0}, {2, 2, 1}};
    const TextureRegion landing{0, 0, {8, 4, 0}, {}};
    EXPECT_FALSE(buffer->CopyTextureToTexture(source, middle, target, landing));
    ASSERT_TRUE(buffer->CopyBufferToTexture(Holding(texels), 0, 0, source, Whole(4)));
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
    EXPECT_FALSE(buffer->CopyTextureToTexture(source, middle, target, landing));
    buffer->EndRenderPass();
    EXPECT_FALSE(buffer->CopyTextureToTexture(source, middle, source, landing));
    EXPECT_FALSE(buffer->CopyTextureToTexture(source, middle, nullptr, landing));
    EXPECT_FALSE(buffer->CopyTextureToTexture(source, middle, Target(kDepth32Float, kSize), landing));
    EXPECT_FALSE(buffer->CopyTextureToTexture(source, middle, Target(kRGBA8Unorm, kSize, 4), landing));
    EXPECT_FALSE(buffer->CopyTextureToTexture(source, {0, 0, {3, 3, 0}, {2, 2, 1}}, target, landing));
    EXPECT_FALSE(buffer->CopyTextureToTexture(source, middle, target, {0, 0, {15, 4, 0}, {}}));
    const Result<void> copied = buffer->CopyTextureToTexture(source, middle, target, landing);
    ASSERT_TRUE(copied) << copied.error().message;
    Run(*buffer);

    const std::vector<Pixel> pixels = Read(target);
    EXPECT_EQ(pixels[At(8, 4)], (Pixel{5, 0, 0, 255}));
    EXPECT_EQ(pixels[At(9, 5)], (Pixel{10, 0, 0, 255}));
    EXPECT_EQ(pixels[At(10, 4)], kBlack);
    EXPECT_EQ(pixels[At(7, 4)], kBlack);
}

TEST_F(MetalDrawTest, DrawsWithObjectsBoundByHandle) {
    const CountedHandles counted;
    DrawBandsThroughHandles();
    EXPECT_EQ(g_handles.retained, g_handles.released);
}

TEST_F(MetalDrawTest, SamplersTakeEveryFilterAndAddressMode) {
    for (std::uint64_t mode = 0; mode <= 5; ++mode) {
        SamplerDescriptor descriptor;
        descriptor.min_filter = descriptor.mag_filter = mode % 2;
        descriptor.mip_filter = mode % 3;
        descriptor.address_s = descriptor.address_t = descriptor.address_r = mode;
        descriptor.max_anisotropy = mode * 4;
        descriptor.compare = mode;
        const auto sampler = Sampler::Create(device_, descriptor);
        ASSERT_TRUE(sampler) << mode << ": " << sampler.error().message;
        EXPECT_NE((*sampler)->handle(), VK_NULL_HANDLE);
    }
}

class MetalWorkerDrawTest : public MetalDrawTest {
protected:
    bool EncodesOnWorker() const override { return true; }

    std::vector<Pixel> PaintCells(CommandQueue& queue, const std::shared_ptr<RenderPipeline>& pipeline) {
        auto target = Target(kRGBA8Unorm, kSize);
        auto made = queue.MakeCommandBuffer();
        EXPECT_TRUE(made) << (made ? "" : made.error().message);
        if (!made || target == nullptr) return {};
        const std::unique_ptr<CommandBuffer> buffer = std::move(*made);
        const auto vertices = Covering();
        const auto still = Holding<float>({0, 0, 0, 0});
        for (int round = 0; round < 3; ++round) {
            EXPECT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
            buffer->SetRenderPipeline(pipeline);
            buffer->SetBuffer(Stage::kVertex, 0, vertices, 0);
            buffer->SetBuffer(Stage::kVertex, 1, still, 0);
            for (std::uint32_t y = 0; y < kSize; ++y) {
                for (std::uint32_t x = 0; x < kSize; ++x) {
                    buffer->SetScissor(x, y, 1, 1);
                    const float red = static_cast<float>(x) / 15.0F, green = static_cast<float>(y) / 15.0F;
                    buffer->SetBuffer(Stage::kFragment, 0,
                                      Holding<float>({red, green, static_cast<float>(round) / 2.0F, 1}), 0);
                    EXPECT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
                }
            }
            buffer->EndRenderPass();
        }
        Run(*buffer);
        return Read(target);
    }
};

TEST_F(MetalWorkerDrawTest, ALongPassEncodedOnTheWorkerDrawsWhatDirectEncodingDraws) {
    auto pipeline = Pipeline(Describe(kTintFragmentShader));
    auto direct = CommandQueue::Create(device_);
    ASSERT_TRUE(pipeline && direct);
    const std::vector<Pixel> on_worker = PaintCells(*queue_, pipeline);
    const std::vector<Pixel> expected = PaintCells(**direct, pipeline);
    ASSERT_EQ(on_worker.size(), std::size_t{kSize} * kSize);
    EXPECT_EQ(on_worker, expected);
    EXPECT_EQ(on_worker[At(15, 0)], (Pixel{255, 0, 255, 255}));
    EXPECT_EQ(on_worker[At(0, 15)], (Pixel{0, 255, 255, 255}));
    EXPECT_EQ(on_worker[At(0, 0)], (Pixel{0, 0, 255, 255}));
}

TEST_F(MetalWorkerDrawTest, ABufferBindsWhatItWasGivenWhateverTheLastBufferOnItsThreadBound) {
    auto target = Target(kRGBA8Unorm, kSize);
    auto pipeline = Pipeline(Describe(kTintFragmentShader));
    ASSERT_TRUE(target && pipeline);
    const auto red = Holding<float>({1, 0, 0, 1});
    const auto paint = [&](const std::vector<std::shared_ptr<Buffer>>& colors) {
        auto buffer = NewBuffer();
        ASSERT_TRUE(buffer);
        ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
        buffer->SetRenderPipeline(pipeline);
        buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
        buffer->SetBuffer(Stage::kVertex, 1, Holding<float>({0, 0, 0, 0}), 0);
        for (const std::shared_ptr<Buffer>& color : colors) {
            buffer->SetBuffer(Stage::kFragment, 0, color, 0);
            EXPECT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
        }
        buffer->EndRenderPass();
        Run(*buffer);
    };
    // Red is the fourth buffer the first one binds; the second binds four
    // others, white fourth, before red.
    paint({Holding<float>({0, 1, 0, 1}), red});
    paint({Holding<float>({0, 0, 1, 1}), Holding<float>({1, 1, 1, 1}), red});
    EXPECT_EQ(Read(target)[At(3, 3)], (Pixel{255, 0, 0, 255}));
}

TEST_F(MetalWorkerDrawTest, ADrawThatCannotRunIsLeftOutAndTheRestOfThePassDraws) {
    auto target = Target(kRGBA8Unorm, kSize);
    auto pipeline = Pipeline(Describe(kTintFragmentShader));
    auto buffer = NewBuffer();
    ASSERT_TRUE(target && pipeline && buffer);
    EXPECT_FALSE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
    EXPECT_FALSE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
    EXPECT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->SetRenderPipeline(pipeline);
    EXPECT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
    BindUniforms(*buffer);
    EXPECT_TRUE(buffer->Draw(static_cast<Primitive>(9), 0, 3, 1, 0));
    EXPECT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    buffer->EndRenderPass();
    Run(*buffer);
    EXPECT_FALSE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    EXPECT_EQ(Read(target)[At(3, 3)], kWhite);
}

TEST_F(MetalWorkerDrawTest, ACommittedBufferIsScheduledThenCompletedAndHandlersKeepCommitOrder) {
    auto target = Target(kRGBA8Unorm, kSize);
    ASSERT_TRUE(target);
    std::vector<int> order;
    std::mutex lock;
    std::vector<std::unique_ptr<CommandBuffer>> buffers;
    for (int i = 0; i < 8; ++i) {
        auto buffer = NewBuffer();
        ASSERT_TRUE(buffer);
        EXPECT_EQ(buffer->status(), CommandStatus::kNotEnqueued);
        ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
        buffer->OnCompleted([&, i] {
            const std::lock_guard guard(lock);
            order.push_back(i);
        });
        ASSERT_TRUE(buffer->Commit());
        EXPECT_NE(buffer->status(), CommandStatus::kNotEnqueued);
        EXPECT_FALSE(buffer->Commit());
        buffers.push_back(std::move(buffer));
    }
    buffers.back()->WaitUntilScheduled();
    const CommandStatus scheduled = buffers.back()->status();
    EXPECT_TRUE(scheduled == CommandStatus::kScheduled || scheduled == CommandStatus::kCompleted);
    for (const auto& buffer : buffers) {
        buffer->WaitUntilCompleted();
        EXPECT_EQ(buffer->status(), CommandStatus::kCompleted);
    }
    const std::lock_guard guard(lock);
    EXPECT_EQ(order, (std::vector<int>{0, 1, 2, 3, 4, 5, 6, 7}));
}

TEST_F(MetalWorkerDrawTest, AnUncommittedBufferEncodesNothing) {
    auto target = Target(kRGBA8Unorm, kSize);
    ASSERT_TRUE(target);
    {
        auto dropped = NewBuffer();
        ASSERT_TRUE(dropped);
        ASSERT_TRUE(dropped->BeginRenderPass(ClearPass(target, {0, 1, 0, 1})));
        dropped->SetViewport({});
        dropped->WaitUntilCompleted();
        EXPECT_EQ(dropped->status(), CommandStatus::kNotEnqueued);
    }
    auto settle = NewBuffer();
    ASSERT_TRUE(settle);
    Run(*settle);
    EXPECT_EQ(target->recorded_layout(), VK_IMAGE_LAYOUT_UNDEFINED);
    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer);
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {1, 0, 0, 1})));
    Run(*buffer);
    EXPECT_EQ(Read(target)[At(5, 5)], (Pixel{255, 0, 0, 255}));
}

TEST_F(MetalWorkerDrawTest, HandlesAreHeldUntilTheEncodeThreadLooksEachUpOnce) {
    const CountedHandles counted;
    DrawBandsThroughHandles();
    EXPECT_EQ(g_handles.retained, 5);
    EXPECT_EQ(g_handles.released, 5);
    EXPECT_EQ(g_handles.looked_up, 7);
    EXPECT_EQ(g_handles.looked_up_by_test, 3);
}

TEST_F(MetalWorkerDrawTest, WithoutHandleHooksObjectsAreLookedUpWhileRecording) {
    const CountedHandles counted;
    SetHandleHooks({});
    DrawBandsThroughHandles();
    EXPECT_EQ(g_handles.retained, 0);
    EXPECT_GT(g_handles.looked_up, 0);
    EXPECT_EQ(g_handles.looked_up_by_test, g_handles.looked_up) << "nothing is left for the encode thread to look up";
}

TEST_F(MetalWorkerDrawTest, APlainTextureBoundByHandleIsNotCopiedWhileRecording) {
    const CountedHandles counted;
    auto target = Target(kRGBA8Unorm, kSize);
    auto red = Target(kRGBA8Unorm, 2);
    ASSERT_TRUE(target && red);
    Wrapped held{nullptr, red, nullptr, nullptr};
    auto buffer = NewBuffer();
    ASSERT_TRUE(buffer);
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
    const long before = red.use_count();
    buffer->SetTexture(Stage::kFragment, 0, &held, WrappedTexture);
    buffer->SetTexture(Stage::kFragment, 1, &held, WrappedTexture);
    EXPECT_EQ(red.use_count(), before);
    EXPECT_EQ(g_handles.retained, 1);
    buffer->EndRenderPass();
    Run(*buffer);
    EXPECT_EQ(g_handles.released, 1);
}

TEST_F(MetalWorkerDrawTest, BuffersThatPresentNothingCannotQueueUpWithoutLimit) {
    auto target = Target(kRGBA8Unorm, kSize);
    auto pipeline = Pipeline(Describe(kTintFragmentShader));
    auto buffer = NewBuffer();
    ASSERT_TRUE(target && pipeline && buffer);
    (void)TakeEncodeThreadCost();
    ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(target, {0, 0, 0, 1})));
    buffer->SetRenderPipeline(pipeline);
    buffer->SetBuffer(Stage::kVertex, 0, Covering(), 0);
    buffer->SetBuffer(Stage::kVertex, 1, Holding<float>({0, 0, 0, 0}), 0);
    buffer->SetBuffer(Stage::kFragment, 0, Holding<float>({0, 0, 1, 1}), 0);
    for (std::uint32_t i = 0; i < 600'000; ++i) {
        buffer->SetScissor(i % kSize, (i / kSize) % kSize, 1, 1);
        ASSERT_TRUE(buffer->Draw(Primitive::kTriangle, 0, 3, 1, 0));
    }
    buffer->EndRenderPass();
    Run(*buffer);
    const std::optional<EncodeThreadCost> cost = TakeEncodeThreadCost();
    ASSERT_TRUE(cost);
    EXPECT_LE(cost->peak_backlog, 256U);
    EXPECT_GT(cost->replay_ns, 0U);
    EXPECT_EQ(buffer->status(), CommandStatus::kCompleted);
    EXPECT_EQ(Read(target)[At(5, 5)], (Pixel{0, 0, 255, 255}));
}

}  // namespace
}  // namespace nightcap::metal
