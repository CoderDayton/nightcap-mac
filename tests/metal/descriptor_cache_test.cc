// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <chrono>
#include <thread>

#include "device_fixture.h"
#include "metal/bindings.h"

namespace nightcap::metal {
namespace {

class DescriptorCacheTest : public MetalDeviceTest {
protected:
    void SetUp() override {
        MetalDeviceTest::SetUp();
        if (IsSkipped() || HasFatalFailure()) return;
        VkDescriptorSetLayoutBinding binding{};
        binding.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        binding.descriptorCount = 1;
        binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        info.bindingCount = 1;
        info.pBindings = &binding;
        ASSERT_EQ(vkCreateDescriptorSetLayout(device_->vulkan().device(), &info, nullptr, &layout_), VK_SUCCESS);
    }
    void TearDown() override {
        if (layout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_->vulkan().device(), layout_, nullptr);
        MetalDeviceTest::TearDown();
    }

    std::shared_ptr<Sampler> MakeSampler() {
        auto sampler = Sampler::Create(device_, {});
        EXPECT_TRUE(sampler);
        return sampler ? std::shared_ptr<Sampler>(std::move(*sampler)) : nullptr;
    }

    Result<VkDescriptorSet> Add(DescriptorCache& cache, const std::shared_ptr<Sampler>& sampler,
                                std::uint64_t submission, std::vector<std::shared_ptr<const void>>& keep,
                                std::uint64_t tag = 0, DescriptorCache::Local* local = nullptr) {
        const VkDescriptorImageInfo image{sampler->handle(), VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        write.pImageInfo = &image;
        const auto key = Key(sampler, tag);
        return cache.Add(key, layout_, std::span(&write, 1), {sampler}, submission, keep, local);
    }

    std::vector<std::uint64_t> Key(const std::shared_ptr<Sampler>& sampler, std::uint64_t tag = 0) const {
        return {reinterpret_cast<std::uint64_t>(layout_), reinterpret_cast<std::uint64_t>(sampler->handle()), tag};
    }

    VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
};

TEST_F(DescriptorCacheTest, ASetIsWrittenOnceAndFoundByLaterCommandBuffers) {
    DescriptorCache cache(device_);
    auto sampler = MakeSampler();
    ASSERT_NE(sampler, nullptr);
    std::vector<std::shared_ptr<const void>> first, second;
    EXPECT_EQ(cache.Find(Key(sampler), 1, first), VK_NULL_HANDLE);
    const Result<VkDescriptorSet> added = Add(cache, sampler, 1, first);
    ASSERT_TRUE(added) << added.error().message;
    EXPECT_EQ(first.size(), 1U);

    EXPECT_EQ(cache.Find(Key(sampler), 2, second), *added);
    EXPECT_EQ(cache.Find(Key(sampler), 2, second), *added);
    EXPECT_EQ(second.size(), 1U) << "a command buffer holds a set once";
    EXPECT_EQ(cache.size(), 1U);
}

TEST_F(DescriptorCacheTest, ALocalHitServesOnlyTheCommandBufferThatKeptTheSet) {
    DescriptorCache cache(device_);
    DescriptorCache::Local local;
    auto sampler = MakeSampler();
    ASSERT_NE(sampler, nullptr);
    std::vector<std::shared_ptr<const void>> first, second;
    const Result<VkDescriptorSet> added = Add(cache, sampler, 1, first, 0, &local);
    ASSERT_TRUE(added) << added.error().message;
    EXPECT_EQ(cache.Find(Key(sampler), 1, first, &local), *added);
    EXPECT_EQ(first.size(), 1U);
    EXPECT_EQ(cache.Find(Key(sampler), 2, second, &local), *added);
    EXPECT_EQ(second.size(), 1U) << "a later command buffer keeps the set itself";
}

TEST_F(DescriptorCacheTest, ASetWhoseResourcesOnlyTheCacheHoldsIsDropped) {
    DescriptorCache cache(device_);
    auto kept = MakeSampler();
    ASSERT_NE(kept, nullptr);
    std::weak_ptr<Sampler> watched;
    std::vector<std::shared_ptr<const void>> keep;
    {
        auto released = MakeSampler();
        ASSERT_NE(released, nullptr);
        watched = released;
        ASSERT_TRUE(Add(cache, released, 1, keep));
    }
    ASSERT_TRUE(Add(cache, kept, 1, keep));
    cache.DropOrphansNow();
    EXPECT_EQ(cache.size(), 1U);
    EXPECT_FALSE(watched.expired()) << "commands in flight still hold it";
    keep.clear();
    EXPECT_TRUE(watched.expired());
    std::vector<std::shared_ptr<const void>> later;
    EXPECT_NE(cache.Find(Key(kept), 2, later), VK_NULL_HANDLE);
}

TEST_F(DescriptorCacheTest, ReleasingOneResourceDropsOnlyTheSetsThatPointAtIt) {
    DescriptorCache cache(device_);
    auto shared = MakeSampler();
    ASSERT_NE(shared, nullptr);
    std::weak_ptr<Sampler> watched;
    std::vector<std::shared_ptr<const void>> keep;
    {
        auto released = MakeSampler();
        ASSERT_NE(released, nullptr);
        watched = released;
        const VkDescriptorImageInfo image{shared->handle(), VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        write.pImageInfo = &image;
        const std::vector<std::uint64_t> both{reinterpret_cast<std::uint64_t>(layout_), 1, 2};
        ASSERT_TRUE(cache.Add(both, layout_, std::span(&write, 1), {shared, released}, 1, keep));
    }
    ASSERT_TRUE(Add(cache, shared, 1, keep));
    keep.clear();
    EXPECT_EQ(cache.size(), 2U);
    cache.DropOrphansNow();
    EXPECT_EQ(cache.size(), 1U);
    EXPECT_TRUE(watched.expired());
    std::vector<std::shared_ptr<const void>> later;
    EXPECT_NE(cache.Find(Key(shared), 2, later), VK_NULL_HANDLE);
    cache.DropOrphansNow();
    EXPECT_EQ(cache.size(), 1U) << "a resource the client still holds keeps its sets";
}

TEST_F(DescriptorCacheTest, EverySetIsFoundAfterTheIndexGrowsWhateverTheLengthOfItsKey) {
    DescriptorCache cache(device_);
    auto sampler = MakeSampler();
    ASSERT_NE(sampler, nullptr);
    const VkDescriptorImageInfo image{sampler->handle(), VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
    write.pImageInfo = &image;
    const auto key = [&](std::uint64_t n) {
        std::vector<std::uint64_t> words(2 + n % 70, n);
        words[0] = reinterpret_cast<std::uint64_t>(layout_);
        return words;
    };
    std::vector<std::shared_ptr<const void>> keep;
    std::vector<VkDescriptorSet> sets;
    for (std::uint64_t n = 0; n < 3000; ++n) {
        const Result<VkDescriptorSet> added = cache.Add(key(n), layout_, std::span(&write, 1), {sampler}, 1, keep);
        ASSERT_TRUE(added) << n;
        sets.push_back(*added);
    }
    std::vector<std::shared_ptr<const void>> later;
    for (std::uint64_t n = 0; n < 3000; ++n) ASSERT_EQ(cache.Find(key(n), 2, later), sets[n]) << n;
    std::vector<std::uint64_t> longer = key(69);
    longer.push_back(0);
    EXPECT_EQ(cache.Find(longer, 2, later), VK_NULL_HANDLE);
}

TEST_F(DescriptorCacheTest, AFullCacheEvictsItsLeastRecentlyUsedHalf) {
    DescriptorCache cache(device_);
    auto sampler = MakeSampler();
    ASSERT_NE(sampler, nullptr);
    std::vector<std::shared_ptr<const void>> keep;
    for (std::uint64_t tag = 0; tag < DescriptorCache::kMostEntries; ++tag) {
        ASSERT_TRUE(Add(cache, sampler, 1, keep, tag));
    }
    keep.clear();
    std::vector<std::shared_ptr<const void>> touch;
    ASSERT_NE(cache.Find(Key(sampler, 0), 2, touch), VK_NULL_HANDLE);
    ASSERT_TRUE(Add(cache, sampler, 2, touch, DescriptorCache::kMostEntries));
    const std::size_t left = cache.size();
    EXPECT_GE(left, DescriptorCache::kMostEntries / 2);
    EXPECT_LE(left, DescriptorCache::kMostEntries / 2 + 2);
    std::vector<std::shared_ptr<const void>> probe;
    EXPECT_NE(cache.Find(Key(sampler, 0), 3, probe), VK_NULL_HANDLE) << "recently used";
    EXPECT_NE(cache.Find(Key(sampler, DescriptorCache::kMostEntries - 1), 3, probe), VK_NULL_HANDLE) << "newest";
    EXPECT_EQ(cache.Find(Key(sampler, 1), 3, probe), VK_NULL_HANDLE) << "oldest unused";
}

TEST_F(DescriptorCacheTest, ASetKeepsWhatItPointsAtUntilItIsEvictedAndDone) {
    const std::uint64_t before = CachedDescriptorSets();
    std::weak_ptr<Sampler> watched;
    {
        DescriptorCache cache(device_);
        std::vector<std::shared_ptr<const void>> keep;
        {
            auto sampler = MakeSampler();
            ASSERT_NE(sampler, nullptr);
            watched = sampler;
            ASSERT_TRUE(Add(cache, sampler, 1, keep));
        }
        EXPECT_FALSE(watched.expired()) << "the cached set still points at the sampler";
        EXPECT_EQ(CachedDescriptorSets(), before + 1);

        auto other = MakeSampler();
        ASSERT_NE(other, nullptr);
        std::vector<std::shared_ptr<const void>> scratch;
        for (int sweep = 0; sweep < 3; ++sweep) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1050));
            for (int i = 0; i < 1024; ++i) (void)cache.Find(Key(other), 2, scratch);
        }
        EXPECT_EQ(cache.size(), 0U);
        EXPECT_FALSE(watched.expired()) << "commands still using the set keep it";
        keep.clear();
        EXPECT_TRUE(watched.expired());
        EXPECT_EQ(CachedDescriptorSets(), before);
    }
}

TEST_F(DescriptorCacheTest, ClearingStageBindingsLetsGoOfEverythingWritten) {
    StageBindings bindings;
    std::shared_ptr<Sampler> sampler = MakeSampler();
    ASSERT_NE(sampler, nullptr);
    const std::weak_ptr<Sampler> watched = sampler;
    bindings.WriteSampler(kSamplerSlots - 1) = sampler;
    bindings.WriteSampler(2) = std::move(sampler);
    bindings.WriteBuffer(kBufferSlots - 1).offset = 64;
    bindings.WriteBuffer(4).offset = 16;
    bindings.Clear();
    EXPECT_TRUE(watched.expired());
    for (const auto& buffer : bindings.buffers) EXPECT_EQ(buffer.offset, 0U);
    for (const auto& bound : bindings.samplers) EXPECT_EQ(bound, nullptr);
    bindings.WriteBuffer(0).offset = 8;
    bindings.Clear();
    EXPECT_EQ(bindings.buffers[0].offset, 0U);
}

// The list only compares pointers, so these stand-ins are never dereferenced.
std::shared_ptr<Texture> StandIn(const std::shared_ptr<int>& owner, std::uintptr_t n) {
    return std::shared_ptr<Texture>(owner, reinterpret_cast<Texture*>(n * 64));
}

TEST(TextureReadsTest, KeepsEachTextureOnceInTheOrderFirstRead) {
    const auto owner = std::make_shared<int>();
    TextureReads reads;
    for (const std::uintptr_t n : {3U, 1U, 3U, 2U, 1U, 3U}) reads.Add(StandIn(owner, n));
    ASSERT_EQ(reads.items().size(), 3U);
    EXPECT_EQ(reads.items()[0], StandIn(owner, 3));
    EXPECT_EQ(reads.items()[1], StandIn(owner, 1));
    EXPECT_EQ(reads.items()[2], StandIn(owner, 2));
}

TEST(TextureReadsTest, StaysExactPastItsFirstTableAndAfterClearing) {
    const auto owner = std::make_shared<int>();
    TextureReads reads;
    for (int round = 0; round < 3; ++round) {
        for (std::uintptr_t n = 1; n <= 1000; ++n) reads.Add(StandIn(owner, n));
        for (std::uintptr_t n = 1000; n >= 1; --n) reads.Add(StandIn(owner, n));
        ASSERT_EQ(reads.items().size(), 1000U) << round;
        EXPECT_EQ(reads.items().back(), StandIn(owner, 1000));
        reads.Clear();
        EXPECT_TRUE(reads.items().empty());
    }
    EXPECT_EQ(owner.use_count(), 1);
}

}
}
