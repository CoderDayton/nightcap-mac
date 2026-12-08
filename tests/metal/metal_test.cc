// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <deque>
#include <thread>

#include "device_fixture.h"
#include "nightcap/metal/capabilities.h"
#include "nightcap/metal/pixel_format.h"
#include "nightcap/metal/resources.h"

namespace nightcap::metal {
namespace {

TEST(PixelFormat, MapsTheFormatsTheClientStartsWith) {
    const auto bgra = FindPixelFormat(kPixelFormatBGRA8Unorm);
    ASSERT_TRUE(bgra);
    EXPECT_EQ(bgra->format, VK_FORMAT_B8G8R8A8_UNORM);
    EXPECT_EQ(bgra->block_bytes, 4);
    EXPECT_FALSE(bgra->alpha_in_red);

    const auto bc1 = FindPixelFormat(kPixelFormatBC1RGBA);
    ASSERT_TRUE(bc1);
    EXPECT_EQ(bc1->format, VK_FORMAT_BC1_RGBA_UNORM_BLOCK);
    EXPECT_EQ(bc1->block_width, 4);
    EXPECT_EQ(bc1->block_bytes, 8);

    const auto depth = FindPixelFormat(kPixelFormatDepth24UnormStencil8);
    ASSERT_TRUE(depth);
    EXPECT_EQ(depth->format, VK_FORMAT_D24_UNORM_S8_UINT);
    EXPECT_EQ(depth->aspects, static_cast<VkImageAspectFlags>(VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT));
}

TEST(PixelFormat, AlphaOnlyIsStoredInRed) {
    const auto a8 = FindPixelFormat(1);
    ASSERT_TRUE(a8);
    EXPECT_EQ(a8->format, VK_FORMAT_R8_UNORM);
    EXPECT_TRUE(a8->alpha_in_red);
}

TEST(PixelFormat, UnknownAndUnsupportedValuesHaveNoFormat) {
    EXPECT_FALSE(FindPixelFormat(0));
    EXPECT_FALSE(FindPixelFormat(2));
    EXPECT_FALSE(FindPixelFormat(160));  // PVRTC
    EXPECT_FALSE(FindPixelFormat(552));  // BGRA10_XR
    EXPECT_FALSE(FindPixelFormat(100000));
}

TEST(PixelFormat, EveryTableEntryIsFound) {
    int found = 0;
    for (std::uint64_t value = 0; value < 600; ++value) {
        const auto format = FindPixelFormat(value);
        if (!format) continue;
        ++found;
        EXPECT_NE(format->format, VK_FORMAT_UNDEFINED) << value;
        EXPECT_GT(format->block_bytes, 0) << value;
    }
    EXPECT_EQ(found, 126);
}

TEST(PixelFormat, VulkanFormatsNameTheirMetalFormat) {
    EXPECT_EQ(FindMetalFormat(VK_FORMAT_B8G8R8A8_UNORM), kPixelFormatBGRA8Unorm);
    EXPECT_EQ(FindMetalFormat(VK_FORMAT_R8G8B8A8_UNORM), 70U);
    // R8Unorm, not the A8Unorm that is stored the same way.
    EXPECT_EQ(FindMetalFormat(VK_FORMAT_R8_UNORM), 10U);
    EXPECT_FALSE(FindMetalFormat(VK_FORMAT_A2B10G10R10_SNORM_PACK32));
}

TEST(PixelFormat, LevelBytesRoundsUpToWholeBlocks) {
    const PixelFormat rgba = *FindPixelFormat(70);
    EXPECT_EQ(LevelBytes(rgba, 3, 3), 36U);
    const PixelFormat bc1 = *FindPixelFormat(kPixelFormatBC1RGBA);
    EXPECT_EQ(LevelBytes(bc1, 3, 3), 8U);
    EXPECT_EQ(LevelBytes(bc1, 5, 4), 16U);
    EXPECT_EQ(LevelBytes(bc1, 1024, 1024), 256U * 256U * 8U);
    const PixelFormat astc = *FindPixelFormat(217);  // 12x10
    EXPECT_EQ(LevelBytes(astc, 13, 10), 32U);
}

TEST(Capabilities, FeatureSetsAreTheMacOnes) {
    for (std::uint64_t set = 10000; set <= 10005; ++set) EXPECT_TRUE(SupportsFeatureSet(set)) << set;
    EXPECT_FALSE(SupportsFeatureSet(0));  // iOS_GPUFamily1_v1
    EXPECT_FALSE(SupportsFeatureSet(10006));
    EXPECT_FALSE(SupportsFeatureSet(30000));  // tvOS
}

TEST(Capabilities, FamiliesAreCommonAndMac) {
    for (const std::uint64_t family : {3001ULL, 3002ULL, 3003ULL, 2001ULL, 2002ULL})
        EXPECT_TRUE(SupportsFamily(family)) << family;
    // Apple2, Apple6 and Apple7 are what the client asks about.
    for (const std::uint64_t family : {1002ULL, 1006ULL, 1007ULL, 4001ULL, 5001ULL})
        EXPECT_FALSE(SupportsFamily(family)) << family;
}

TEST(Capabilities, SampleCountsMustBeSupportedPowersOfTwo) {
    DeviceCapabilities capabilities;
    capabilities.sample_counts = VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT;
    EXPECT_TRUE(SupportsSampleCount(capabilities, 1));
    EXPECT_TRUE(SupportsSampleCount(capabilities, 4));
    EXPECT_FALSE(SupportsSampleCount(capabilities, 8));
    EXPECT_FALSE(SupportsSampleCount(capabilities, 3));
    EXPECT_FALSE(SupportsSampleCount(capabilities, 0));
    EXPECT_FALSE(SupportsSampleCount(capabilities, 1ULL << 40));
}

TEST_F(MetalDeviceTest, DescribesTheRealDevice) {
    const DeviceCapabilities& capabilities = device_->capabilities();
    EXPECT_EQ(capabilities.name, device_->vulkan().name());
    EXPECT_TRUE(SupportsSampleCount(capabilities, 1));
    EXPECT_GT(capabilities.recommended_working_set, 64ULL << 20);
    EXPECT_GT(capabilities.max_buffer_length, 64ULL << 20);
    EXPECT_LE(capabilities.max_buffer_length, capabilities.recommended_working_set);
}

TEST_F(MetalDeviceTest, SharedBufferIsMappedAndCounted) {
    EXPECT_EQ(device_->allocated_bytes(), 0U);
    {
        auto buffer = Buffer::Create(device_, 1000, StorageMode::kShared);
        ASSERT_TRUE(buffer) << buffer.error().message;
        EXPECT_EQ((*buffer)->length(), 1000U);
        ASSERT_NE((*buffer)->contents(), nullptr);
        static_cast<std::uint8_t*>((*buffer)->contents())[999] = 7;
        EXPECT_EQ(static_cast<std::uint8_t*>((*buffer)->contents())[999], 7);
        EXPECT_GE(device_->allocated_bytes(), 1000U);
    }
    EXPECT_EQ(device_->allocated_bytes(), 0U);
}

TEST_F(MetalDeviceTest, FreedLargeSharedBufferComesBackZeroed) {
    constexpr std::uint64_t kLength = std::uint64_t{4} << 20;
    void* first = nullptr;
    {
        auto buffer = Buffer::Create(device_, kLength, StorageMode::kShared);
        ASSERT_TRUE(buffer) << buffer.error().message;
        first = (*buffer)->contents();
        std::memset(first, 0xAB, kLength);
    }
    EXPECT_EQ(device_->allocated_bytes(), 0U);
    bool recycled = false;
    for (int attempt = 0; attempt < 200 && !recycled; ++attempt) {
        auto again = Buffer::Create(device_, kLength, StorageMode::kShared);
        ASSERT_TRUE(again) << again.error().message;
        if ((*again)->contents() != first) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }
        recycled = true;
        const auto* bytes = static_cast<const std::uint8_t*>((*again)->contents());
        EXPECT_TRUE(std::all_of(bytes, bytes + kLength, [](std::uint8_t b) { return b == 0; }));
        EXPECT_EQ((*again)->length(), kLength);
    }
    EXPECT_TRUE(recycled);
}

TEST_F(MetalDeviceTest, RecyclerKeepsUpWithAStreamOfStagingBuffers) {
    constexpr std::uint64_t kLength = std::uint64_t{12630} << 10;
    constexpr int kCreates = 300;
    constexpr int kInFlight = 15;
    std::deque<std::shared_ptr<Buffer>> live;
    int fast = 0;
    for (int i = 0; i < kCreates; ++i) {
        const auto started = std::chrono::steady_clock::now();
        auto buffer = Buffer::Create(device_, kLength, StorageMode::kShared);
        ASSERT_TRUE(buffer) << buffer.error().message;
        if (std::chrono::steady_clock::now() - started < std::chrono::microseconds(300)) ++fast;
        live.push_back(std::move(*buffer));
        if (live.size() > kInFlight) live.pop_front();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    EXPECT_GE(fast, kCreates * 8 / 10) << "only " << fast << " of " << kCreates << " creates were recycled";
}

TEST_F(MetalDeviceTest, PrivateBufferHasNoContents) {
    auto buffer = Buffer::Create(device_, 64, StorageMode::kPrivate);
    ASSERT_TRUE(buffer) << buffer.error().message;
    EXPECT_EQ((*buffer)->contents(), nullptr);
}

TEST_F(MetalDeviceTest, RejectsEmptyAndOversizedBuffers) {
    EXPECT_FALSE(Buffer::Create(device_, 0, StorageMode::kShared));
    EXPECT_FALSE(Buffer::Create(device_, device_->capabilities().max_buffer_length + 1, StorageMode::kShared));
}

TEST_F(MetalDeviceTest, MakesTheClientsProbeTexture) {
    TextureDescriptor descriptor;
    descriptor.pixel_format = kPixelFormatBC1RGBA;
    descriptor.width = 3;
    descriptor.height = 3;
    descriptor.storage = StorageMode::kPrivate;
    auto texture = Texture::Create(device_, descriptor);
    ASSERT_EQ(texture.has_value(), device_->capabilities().bc_textures) << (texture ? "" : texture.error().message);
    if (!texture) return;
    EXPECT_NE((*texture)->image(), VK_NULL_HANDLE);
    EXPECT_NE((*texture)->view(), VK_NULL_HANDLE);
    EXPECT_FALSE((*texture)->is_drawable());
    EXPECT_GT(device_->allocated_bytes(), 0U);
}

TEST_F(MetalDeviceTest, MakesRenderTargetsCubesAndVolumes) {
    TextureDescriptor target;
    target.pixel_format = kPixelFormatBGRA8Unorm;
    target.width = 256;
    target.height = 128;
    target.usage = kTextureUsageShaderRead | kTextureUsageRenderTarget;
    EXPECT_TRUE(Texture::Create(device_, target));

    TextureDescriptor depth = target;
    depth.pixel_format = 252;  // Depth32Float
    EXPECT_TRUE(Texture::Create(device_, depth));

    TextureDescriptor cube;
    cube.type = TextureType::kCube;
    cube.pixel_format = 70;
    cube.width = cube.height = 64;
    cube.mip_levels = 7;
    EXPECT_TRUE(Texture::Create(device_, cube));

    TextureDescriptor volume;
    volume.type = TextureType::k3D;
    volume.pixel_format = 70;
    volume.width = volume.height = volume.depth = 16;
    EXPECT_TRUE(Texture::Create(device_, volume));

    TextureDescriptor alpha;
    alpha.pixel_format = 1;
    alpha.width = alpha.height = 8;
    EXPECT_TRUE(Texture::Create(device_, alpha));
}

TEST_F(MetalDeviceTest, RejectsDescriptorsMetalWouldReject) {
    TextureDescriptor base;
    base.pixel_format = 70;
    base.width = base.height = 4;

    TextureDescriptor bad = base;
    bad.pixel_format = 160;  // PVRTC
    EXPECT_FALSE(Texture::Create(device_, bad));
    bad = base;
    bad.width = 0;
    EXPECT_FALSE(Texture::Create(device_, bad));
    bad = base;
    bad.sample_count = 3;
    EXPECT_FALSE(Texture::Create(device_, bad));
    bad = base;
    bad.sample_count = 4;  // only a multisample type may have samples
    EXPECT_FALSE(Texture::Create(device_, bad));
    bad = base;
    bad.depth = 2;  // only a 3D texture has depth
    EXPECT_FALSE(Texture::Create(device_, bad));
    bad = base;
    bad.type = TextureType::kCube;
    bad.height = 8;
    EXPECT_FALSE(Texture::Create(device_, bad));
    bad = base;
    bad.width = 1U << 30;
    EXPECT_FALSE(Texture::Create(device_, bad));
    bad = base;
    bad.type = static_cast<TextureType>(42);
    EXPECT_FALSE(Texture::Create(device_, bad));
}

TEST(Texture, WrapsASwapchainImageWithoutOwningIt) {
    const auto texture = Texture::WrapSwapchainImage(VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE,
                                                     kPixelFormatBGRA8Unorm, {640, 360}, nullptr, 0);
    EXPECT_TRUE(texture->is_drawable());
    EXPECT_TRUE(texture->IsLive());
    EXPECT_EQ(texture->AttachmentView(1, 0), VK_NULL_HANDLE);
    EXPECT_EQ(texture->descriptor().width, 640U);
    EXPECT_EQ(texture->descriptor().height, 360U);
    EXPECT_EQ(texture->format().format, VK_FORMAT_B8G8R8A8_UNORM);
}

}
}
