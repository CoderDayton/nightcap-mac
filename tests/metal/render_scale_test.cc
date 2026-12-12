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
#include "metal/render_scale.h"
#include "metal/scene_upscale.h"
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

// Roblox's AO reads its half and quarter images as exact halves of the screen: rounding each on its own
// (2305 / 1152 / 576) drifts a pixel across the screen and draws a seam where it does.
TEST(RenderScaleTest, HalvedTargetsStayExactHalvesOfTheScreensTarget) {
    const auto made = [](std::uint32_t width, std::uint32_t height) {
        const ScaledTarget fit = FitTarget(Target(width, height), kScreen, 67);
        EXPECT_EQ(fit.fit, TargetFit::kScaled) << width << "x" << height;
        return fit.size;
    };
    const VkExtent2D full = made(3440, 1360);
    const VkExtent2D half = made(1720, 680);
    const VkExtent2D quarter = made(860, 340);
    EXPECT_EQ(full.width, 2304U);
    EXPECT_EQ(full.height, 912U);
    EXPECT_EQ(half.width * 2, full.width);
    EXPECT_EQ(half.height * 2, full.height);
    EXPECT_EQ(quarter.width * 4, full.width);
    EXPECT_EQ(quarter.height * 4, full.height);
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

TEST_F(MetalDeviceTest, FindsTheTexelStepsOfEveryAoPassOnly) {
    LoadScaledShaders(NIGHTCAP_SHADER_PACK);
    for (const char* name : {"HBAODepthDownFS", "GenNormalsFS", "HbaoFS", "SSAOBlurXFS", "DilateTemporalFS"}) {
        const std::shared_ptr<Function> pass = FirstVariant(device_, name);
        ASSERT_NE(pass, nullptr) << name;
        const auto code = pass->Compile();
        ASSERT_TRUE(code) << name;
        EXPECT_NE(AoStepsSlot(*pass, (*code)->entry), std::nullopt) << name;
    }
    const std::shared_ptr<Function> other = FirstVariant(device_, "DefaultUnifiedFlatPBROpaqueFS");
    ASSERT_NE(other, nullptr);
    const auto other_code = other->Compile();
    ASSERT_TRUE(other_code);
    EXPECT_EQ(AoStepsSlot(*other, (*other_code)->entry), std::nullopt);
}

#endif

TEST(RenderScaleTest, NoTargetIsMadeEmpty) {
    const ScaledTarget fit = FitTarget(Target(1, 1), {1, 1}, 1);
    EXPECT_EQ(fit.size.width, 1U);
    EXPECT_EQ(fit.size.height, 1U);
}

}
}
