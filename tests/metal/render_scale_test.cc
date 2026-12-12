// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <cstring>
#include <string_view>

#include "../air/shader_pack.h"
#include "device_fixture.h"
#include "metal/ao_scale.h"
#include "metal/bindings.h"
#include "metal/bloom_scale.h"
#include "metal/cloud_scale.h"
#include "metal/render_scale.h"
#include "metal/scene_upscale.h"
#include "metal/viewport_scale.h"
#include "nightcap/air/reflection.h"
#include "nightcap/air/metallib.h"
#include "nightcap/metal/shader.h"
#include "nightcap/metal/upscale.h"

namespace nightcap::metal {
namespace {

constexpr VkExtent2D kScreen{3440, 1360};

TextureDescriptor Target(std::uint32_t width, std::uint32_t height) {
    TextureDescriptor d;
    d.pixel_format = 70;
    d.width = width;
    d.height = height;
    d.usage = kTextureUsageShaderRead | kTextureUsageRenderTarget;
    d.storage = StorageMode::kPrivate;
    return d;
}

void ExpectScaled(const TextureDescriptor& d, std::uint32_t width, std::uint32_t height) {
    const ScaledTarget fit = FitTarget(d, kScreen, 50);
    EXPECT_EQ(fit.fit, TargetFit::kScaled) << d.width << "x" << d.height;
    EXPECT_EQ(fit.size.width, width);
    EXPECT_EQ(fit.size.height, height);
}

// The sizes a frame of 0.748 drew to at 3440x1360.
TEST(RenderScaleTest, ScalesTheScreenSizedTargetsAndTheBloomChain) {
    ExpectScaled(Target(3440, 1360), 1720, 680);
    ExpectScaled(Target(1720, 680), 860, 340);
    ExpectScaled(Target(860, 340), 430, 170);
    ExpectScaled(Target(215, 85), 108, 43);
    ExpectScaled(Target(107, 42), 54, 21);
    TextureDescriptor depth = Target(3440, 1360);
    depth.pixel_format = 252;
    ExpectScaled(depth, 1720, 680);
}

TEST(RenderScaleTest, KeepsShadowMapsAndOtherFixedSizes) {
    EXPECT_EQ(FitTarget(Target(1024, 1024), kScreen, 50).fit, TargetFit::kKeep);
    EXPECT_EQ(FitTarget(Target(128, 128), kScreen, 50).fit, TargetFit::kKeep);
    EXPECT_EQ(FitTarget(Target(3440, 680), kScreen, 50).fit, TargetFit::kKeep);
    EXPECT_EQ(FitTarget(Target(53, 21), kScreen, 50).fit, TargetFit::kKeep);
}

TEST(RenderScaleTest, KeepsWhatIsNotAPrivateSingleLevelRenderTarget) {
    TextureDescriptor sampled = Target(3440, 1360);
    sampled.usage = kTextureUsageShaderRead;
    EXPECT_EQ(FitTarget(sampled, kScreen, 50).fit, TargetFit::kKeep);
    TextureDescriptor mipped = Target(3440, 1360);
    mipped.mip_levels = 2;
    EXPECT_EQ(FitTarget(mipped, kScreen, 50).fit, TargetFit::kKeep);
    TextureDescriptor cube = Target(3440, 1360);
    cube.type = TextureType::kCube;
    EXPECT_EQ(FitTarget(cube, kScreen, 50).fit, TargetFit::kKeep);
    TextureDescriptor readable = Target(3440, 1360);
    readable.storage = StorageMode::kManaged;
    EXPECT_EQ(FitTarget(readable, kScreen, 50).fit, TargetFit::kReadable);
}

// AoBlurUpsampleCS writes its ambient occlusion one thread a pixel over the size the client asked for.
TEST(RenderScaleTest, KeepsWhatShadersWriteAtFullSize) {
    TextureDescriptor written = Target(3440, 1360);
    written.usage |= kTextureUsageShaderWrite;
    // R8Unorm, R16Float, RG16Float.
    for (const std::uint64_t format : {10U, 25U, 65U}) {
        written.pixel_format = format;
        EXPECT_EQ(FitTarget(written, kScreen, 67).fit, TargetFit::kWritten) << format;
    }
    // A scene's colour (RGBA8Unorm, RGBA16Float, RGB10A2Unorm) stays scaled even if shaders may write it.
    for (const std::uint64_t format : {70U, 115U, 90U}) {
        written.pixel_format = format;
        EXPECT_EQ(FitTarget(written, kScreen, 67).fit, TargetFit::kScaled) << format;
    }
}

TEST(RenderScaleTest, AScaledDispatchCoversOnlyTheImageAsMade) {
    using Groups = std::array<std::uint32_t, 3>;
    EXPECT_EQ(ScaledGroups({215, 85, 1}, {16, 16, 1}, {3440, 1360}, {2305, 911}), (Groups{145, 57, 1}));
    EXPECT_EQ(ScaledGroups({215, 85, 1}, {16, 16, 1}, {3440, 1360}, {3440, 1360}), (Groups{215, 85, 1}));
    EXPECT_EQ(ScaledGroups({1, 1, 1}, {16, 16, 1}, {3440, 1360}, {2305, 911}), (Groups{1, 1, 1}));
}

TEST(RenderScaleTest, FullScaleOrNoScreenKeepsEverything) {
    EXPECT_EQ(FitTarget(Target(3440, 1360), kScreen, 100).fit, TargetFit::kKeep);
    EXPECT_EQ(FitTarget(Target(3440, 1360), {0, 0}, 50).fit, TargetFit::kKeep);
}

// A loading screen covers the 3D world for seconds while it draws at hundreds of frames a second.
TEST(TakeoverWatchTest, GivesUpOnlyOnFramesThatShowTheSceneWithoutTheUpscaler) {
    constexpr VkExtent2D kDrawn{2305, 911};
    TakeoverWatch watch;
    for (std::uint32_t i = 0; i < 5 * TakeoverWatch::kGiveUpAfter; ++i) {
        watch.SceneDrawn(kDrawn);
        watch.SceneDrawn(kDrawn);
        ASSERT_FALSE(watch.FrameShown({})) << "frame " << i;
    }
    for (std::uint32_t i = 0; i < 5 * TakeoverWatch::kGiveUpAfter; ++i) {
        ASSERT_FALSE(watch.FrameShown(kDrawn)) << "a frame with no 3D pass, " << i;
    }
    for (std::uint32_t i = 1; i < TakeoverWatch::kGiveUpAfter; ++i) {
        watch.SceneDrawn(kDrawn);
        ASSERT_FALSE(watch.FrameShown(kDrawn)) << "frame " << i;
    }
    watch.Upscaled();
    for (std::uint32_t i = 1; i < TakeoverWatch::kGiveUpAfter; ++i) {
        watch.SceneDrawn(kDrawn);
        ASSERT_FALSE(watch.FrameShown({3440, 1360})) << "frame " << i;
    }
    watch.SceneDrawn(kDrawn);
    EXPECT_TRUE(watch.FrameShown(kDrawn));
    watch.SceneDrawn(kDrawn);
    EXPECT_FALSE(watch.FrameShown(kDrawn)) << "gives up once";
}

TEST(TakeoverWatchTest, AnUpscaledFramesScenePassIsNotCountedLater) {
    constexpr VkExtent2D kDrawn{2305, 911};
    TakeoverWatch watch;
    watch.SceneDrawn(kDrawn);
    watch.Upscaled();
    EXPECT_FALSE(watch.FrameShown(kDrawn)) << "the next frame has no 3D pass";
    for (std::uint32_t i = 1; i < TakeoverWatch::kGiveUpAfter; ++i) {
        watch.SceneDrawn(kDrawn);
        ASSERT_FALSE(watch.FrameShown(kDrawn)) << "frame " << i;
    }
    watch.SceneDrawn(kDrawn);
    EXPECT_TRUE(watch.FrameShown(kDrawn));
}

// The screen pass samples the scene's own scaled image, which is smaller than the size the client asked for.
TEST_F(MetalDeviceTest, AScaledSceneImageMatchesTheScenesSize) {
    NoteScreenSize(kScreen.width, kScreen.height);
    SetSceneRenderScale(67);
    auto made = Texture::Create(device_, Target(kScreen.width, kScreen.height));
    SetSceneRenderScale(100);
    ASSERT_TRUE(made) << made.error().message;
    const std::shared_ptr<Texture> scene(std::move(*made));
    ASSERT_TRUE(scene->scaled());
    SceneMatch match;
    match.any = true;
    match.area = kScreen;
    EXPECT_TRUE(match.Fits(scene.get()));
    auto other = Texture::Create(device_, Target(1720, 680));
    ASSERT_TRUE(other) << other.error().message;
    EXPECT_FALSE(match.Fits(other->get()));
}

// Screen-sized render targets like the scene, yet drawn to in full: made smaller, the GPU faults.
TEST_F(MetalDeviceTest, TheUpscalersResultImagesStayAtFullSize) {
    NoteScreenSize(kScreen.width, kScreen.height);
    SetSceneRenderScale(67);
    const TextureDescriptor scene = Target(kScreen.width, kScreen.height);
    auto shown = device_->upscaler().Shown(device_, scene, kScreen);
    auto smoothed = device_->upscaler().Smoothed(device_, scene, kScreen);
    SetSceneRenderScale(100);
    ASSERT_TRUE(shown) << shown.error().message;
    ASSERT_TRUE(smoothed) << smoothed.error().message;
    for (const std::shared_ptr<Texture>& image : {*shown, *smoothed}) {
        EXPECT_FALSE(image->scaled());
        EXPECT_EQ(image->descriptor().width, kScreen.width);
        EXPECT_EQ(image->descriptor().height, kScreen.height);
    }
}

// A cloud pass's CB4[0].xy, 2 / its asked size, follows the image it draws to, once.
TEST_F(MetalDeviceTest, CloudSizesFollowAScaledPassOnce) {
    auto made = Buffer::Create(device_, 256, StorageMode::kShared);
    ASSERT_TRUE(made) << made.error().message;
    StageBindings fragment;
    fragment.buffers[4] = {std::shared_ptr<Buffer>(std::move(*made)), 64};
    auto* const at = static_cast<std::byte*>(fragment.buffers[4].buffer->contents()) + 64;
    const float asked[2] = {2.0F / 860, 2.0F / 340};
    std::memcpy(at, asked, sizeof asked);
    const auto read = [at] {
        float now[2];
        std::memcpy(now, at, sizeof now);
        return std::pair{now[0], now[1]};
    };

    ScaleCloudSize(fragment, 4, {860, 340}, {860, 340});
    EXPECT_EQ(read(), std::pair(asked[0], asked[1]));
    ScaleCloudSize(fragment, 4, {860, 340}, {430, 170});
    EXPECT_FLOAT_EQ(read().first, 2.0F / 430);
    EXPECT_FLOAT_EQ(read().second, 2.0F / 170);
    // The next draw from the same constants.
    ScaleCloudSize(fragment, 4, {860, 340}, {430, 170});
    EXPECT_FLOAT_EQ(read().first, 2.0F / 430);
    // The client writes the next frame's.
    std::memcpy(at, asked, sizeof asked);
    ScaleCloudSize(fragment, 4, {860, 340}, {430, 170});
    EXPECT_FLOAT_EQ(read().second, 2.0F / 170);
}

// Surface shaders read the ambient-occlusion image at gl_FragCoord * invViewportWH.
TEST_F(MetalDeviceTest, InvViewportFollowsAScaledPassOnce) {
    auto made = Buffer::Create(device_, 4096, StorageMode::kShared);
    ASSERT_TRUE(made) << made.error().message;
    StageBindings fragment;
    fragment.buffers[0] = {std::shared_ptr<Buffer>(std::move(*made)), 1024};
    auto* const block = static_cast<std::byte*>(fragment.buffers[0].buffer->contents()) + 1024;
    auto* const at = block + kInvViewportAt;
    const float asked[2] = {1.0F / 3440, 1.0F / 1360};
    std::memcpy(at, asked, sizeof asked);
    const auto read = [at] {
        float now[2];
        std::memcpy(now, at, sizeof now);
        return std::pair{now[0], now[1]};
    };

    EXPECT_EQ(ScaleViewportSize(fragment, 0, {3440, 1360}, {3440, 1360}), nullptr);
    EXPECT_EQ(read(), std::pair(asked[0], asked[1]));
    EXPECT_EQ(ScaleViewportSize(fragment, 0, {3440, 1360}, {2305, 911}), block);
    EXPECT_FLOAT_EQ(read().first, 1.0F / 2305);
    EXPECT_FLOAT_EQ(read().second, 1.0F / 911);
    // The see-through pass after it, from the same constants.
    EXPECT_EQ(ScaleViewportSize(fragment, 0, {3440, 1360}, {2305, 911}), block);
    EXPECT_FLOAT_EQ(read().first, 1.0F / 2305);
    std::memcpy(at, asked, sizeof asked);
    ScaleViewportSize(fragment, 0, {3440, 1360}, {2305, 911});
    EXPECT_FLOAT_EQ(read().second, 1.0F / 911);
}

TEST(ViewportScaleTest, FindsTheGlobalsSlot) {
    air::EntryPoint entry;
    air::Argument texture;
    texture.kind = air::Argument::Kind::kTexture;
    air::Argument params;
    params.kind = air::Argument::Kind::kBuffer;
    params.index = 1;
    params.type_name = "CB1";
    params.buffer_size = 160;
    air::Argument globals = params;
    globals.index = 0;
    globals.type_name = "CB0";
    globals.buffer_size = 992;
    entry.arguments = {texture, params};
    EXPECT_EQ(GlobalsSlot(entry), std::nullopt);
    entry.arguments.push_back(globals);
    EXPECT_EQ(GlobalsSlot(entry), 0U);
    // A smaller CB0 is some other shader's constants.
    entry.arguments.back().buffer_size = 64;
    EXPECT_EQ(GlobalsSlot(entry), std::nullopt);
}

#ifdef NIGHTCAP_SHADER_PACK
std::shared_ptr<Function> FirstVariant(const std::shared_ptr<Device>& device, std::string_view name) {
    const std::string_view names[] = {name};
    const Result<std::vector<PackShader>> shaders = ReadShaderPack(air::ShaderPack(), names);
    if (!shaders || shaders->empty()) return nullptr;
    const auto library = Library::Create(device, shaders->front().metallib);
    return library && !(*library)->functions().empty() ? (*library)->functions().front() : nullptr;
}

TEST_F(MetalDeviceTest, FindsTheAoUpsamplersConstantsAndOutputOnly) {
    LoadScaledShaders(NIGHTCAP_SHADER_PACK);
    const std::shared_ptr<Function> upsample = FirstVariant(device_, "AoBlurUpsampleCS");
    ASSERT_NE(upsample, nullptr);
    const auto code = upsample->Compile();
    ASSERT_TRUE(code);
    const std::optional<AoSlots> slots = AoUpsampleSlots(*upsample, (*code)->entry);
    ASSERT_NE(slots, std::nullopt);
    for (const air::Argument& argument : (*code)->entry.arguments) {
        if (argument.kind == air::Argument::Kind::kBuffer && argument.index == slots->constants) {
            EXPECT_EQ(argument.type_name, "CB1");
        }
        if (argument.kind == air::Argument::Kind::kTexture && argument.index == slots->output) {
            EXPECT_TRUE(air::IsStorage(argument.access));
        }
    }
    const std::shared_ptr<Function> other = FirstVariant(device_, "SSAOCompositFS");
    ASSERT_NE(other, nullptr);
    const auto other_code = other->Compile();
    ASSERT_TRUE(other_code);
    EXPECT_EQ(AoUpsampleSlots(*other, (*other_code)->entry), std::nullopt);
}

TEST_F(MetalDeviceTest, FindsTheHbaoDepthPassConstantsAndDepthOnly) {
    LoadScaledShaders(NIGHTCAP_SHADER_PACK);
    const std::shared_ptr<Function> depth_down = FirstVariant(device_, "HBAODepthDownFS");
    ASSERT_NE(depth_down, nullptr);
    const auto code = depth_down->Compile();
    ASSERT_TRUE(code);
    const std::optional<AoSlots> slots = AoDepthDownSlots(*depth_down, (*code)->entry);
    ASSERT_NE(slots, std::nullopt);
    bool depth = false;
    for (const air::Argument& argument : (*code)->entry.arguments) {
        if (argument.kind == air::Argument::Kind::kBuffer && argument.index == slots->constants) {
            EXPECT_EQ(argument.type_name, "CB1");
        }
        depth = depth || (argument.kind == air::Argument::Kind::kTexture && argument.index == slots->output);
    }
    EXPECT_TRUE(depth);
    for (const std::string_view name : {"HbaoFS", "SSAODepthDownFS"}) {
        const std::shared_ptr<Function> other = FirstVariant(device_, name);
        ASSERT_NE(other, nullptr) << name;
        const auto other_code = other->Compile();
        ASSERT_TRUE(other_code) << name;
        EXPECT_EQ(AoDepthDownSlots(*other, (*other_code)->entry), std::nullopt) << name;
    }
}

TEST_F(MetalDeviceTest, FindsTheSizeSlotOfTheClientsCloudShadersOnly) {
    LoadScaledShaders(NIGHTCAP_SHADER_PACK);
    for (const std::string_view name : {"CloudsDistFS", "CloudsWindFS"}) {
        const std::shared_ptr<Function> clouds = FirstVariant(device_, name);
        ASSERT_NE(clouds, nullptr) << name;
        const auto code = clouds->Compile();
        ASSERT_TRUE(code) << name;
        EXPECT_NE(CloudSizeSlot(*clouds, (*code)->entry), std::nullopt) << name;
    }
    const std::shared_ptr<Function> other = FirstVariant(device_, "ImageProcessFS");
    ASSERT_NE(other, nullptr);
    const auto other_code = other->Compile();
    ASSERT_TRUE(other_code);
    EXPECT_EQ(CloudSizeSlot(*other, (*other_code)->entry), std::nullopt);
}
#endif

TEST(RenderScaleTest, NoTargetIsMadeEmpty) {
    const ScaledTarget fit = FitTarget(Target(1, 1), {1, 1}, 1);
    EXPECT_EQ(fit.size.width, 1U);
    EXPECT_EQ(fit.size.height, 1U);
}

}
}
