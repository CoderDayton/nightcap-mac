// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <string>
#include <vector>

#include "bc_decode.h"
#include "dump_worker.h"
#include "texture_override_fixture.h"

namespace nightcap::graphics {
namespace {

namespace fs = std::filesystem;
using testing::Bytes;
using testing::FakeTarget;
using testing::Snapshot;
using testing::Solid;
using testing::TextureOverrideTest;

TEST_F(TextureOverrideTest, UploadReturnsBeforeTheOverrideIsShown) {
    const std::vector<std::uint8_t> level = Bytes(64, 1);
    AddOverride(level, 4, 4, Solid(4, 4, 1));
    const TextureOverrides overrides(packs_, {});
    auto target = std::make_shared<FakeTarget>();
    std::promise<void> release;
    target->gate = release.get_future().share();
    std::future<void> entered = target->entered.get_future();
    auto session = overrides.Attach({TexelLayout::kRgba8, 4, 4, 1}, target);
    session->LevelZeroUploaded(Snapshot(level, 16));
    ASSERT_EQ(entered.wait_for(std::chrono::seconds(10)), std::future_status::ready);
    {
        const std::lock_guard guard(target->lock);
        EXPECT_TRUE(target->shows.empty());
    }
    release.set_value();
    overrides.WaitIdle();
    EXPECT_EQ(target->shows.size(), 1U);
}

TEST_F(TextureOverrideTest, DetachedSessionIsNeverShown) {
    const std::vector<std::uint8_t> level = Bytes(64, 1);
    AddOverride(level, 4, 4, Solid(4, 4, 1));
    const TextureOverrides overrides(packs_, {});
    auto first = std::make_shared<FakeTarget>();
    std::promise<void> release;
    first->gate = release.get_future().share();
    std::future<void> entered = first->entered.get_future();
    auto busy = overrides.Attach({TexelLayout::kRgba8, 4, 4, 1}, first);
    busy->LevelZeroUploaded(Snapshot(level, 16));
    ASSERT_EQ(entered.wait_for(std::chrono::seconds(10)), std::future_status::ready);
    auto second = std::make_shared<FakeTarget>();
    auto gone = overrides.Attach({TexelLayout::kRgba8, 4, 4, 1}, second);
    gone->LevelZeroUploaded(Snapshot(level, 16));
    gone.reset();
    release.set_value();
    overrides.WaitIdle();
    EXPECT_EQ(first->shows.size(), 1U);
    EXPECT_TRUE(second->shows.empty());
}

TEST_F(TextureOverrideTest, DumpsDecodedTexelsOncePerKey) {
    std::vector<std::uint8_t> block{0x00, 0xF8, 0x1F, 0x00, 0, 0, 0, 0};
    const TextureOverrides overrides({}, dumps_);
    auto session = overrides.Attach({TexelLayout::kBc1, 4, 4, 1}, nullptr);
    ASSERT_NE(session, nullptr);
    session->LevelZeroUploaded(Snapshot(block, 8));
    overrides.WaitIdle();
    const fs::path file = dumps_ / texture::OverrideFileName(KeyOf(block, 4, 4));
    const Result<RgbaImage> dumped = texture::ReadPng(file);
    ASSERT_TRUE(dumped) << file;
    std::vector<std::uint8_t> red;
    for (int i = 0; i < 16; ++i) red.insert(red.end(), {255, 0, 0, 255});
    EXPECT_EQ(dumped->pixels, red);
    fs::remove(file);
    session->LevelZeroUploaded(Snapshot(block, 8));
    overrides.WaitIdle();
    EXPECT_FALSE(fs::exists(file));
}

TEST_F(TextureOverrideTest, ExistingDumpFilesAreNotRewritten) {
    const std::vector<std::uint8_t> level = Bytes(64, 4);
    fs::create_directories(dumps_);
    const fs::path file = dumps_ / texture::OverrideFileName(KeyOf(level, 4, 4));
    std::ofstream(file) << "kept";
    const TextureOverrides overrides({}, dumps_);
    auto session = overrides.Attach({TexelLayout::kBgra8, 4, 4, 1}, nullptr);
    session->LevelZeroUploaded(Snapshot(level, 16));
    const std::vector<std::uint8_t> other = Bytes(64, 5);
    session->LevelZeroUploaded(Snapshot(other, 16));
    overrides.WaitIdle();
    EXPECT_TRUE(fs::exists(dumps_ / texture::OverrideFileName(KeyOf(other, 4, 4))));
    std::ifstream in(file);
    std::string text;
    in >> text;
    EXPECT_EQ(text, "kept");
}

TEST_F(TextureOverrideTest, DuplicateKeysKeepTheFirstFileAndWarn) {
    const std::vector<std::uint8_t> level = Bytes(64, 8);
    const std::string name = texture::OverrideFileName(KeyOf(level, 4, 4));
    std::string upper = name;
    for (std::size_t i = 0; i < 16; ++i)
        upper[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(upper[i])));
    ASSERT_TRUE(texture::WritePng(packs_ / name, Solid(4, 4, 10)));
    ASSERT_TRUE(texture::WritePng(packs_ / upper, Solid(4, 4, 20)));
    if (upper == name) GTEST_SKIP() << "the hash has no letters";
    ::testing::internal::CaptureStderr();
    const TextureOverrides overrides(packs_, {});
    const std::string log = ::testing::internal::GetCapturedStderr();
    EXPECT_NE(log.find("override duplicate"), std::string::npos);
    auto target = std::make_shared<FakeTarget>();
    auto session = overrides.Attach({TexelLayout::kRgba8, 4, 4, 1}, target);
    session->LevelZeroUploaded(Snapshot(level, 16));
    overrides.WaitIdle();
    ASSERT_EQ(target->shows.size(), 1U);
    EXPECT_EQ(target->shows[0].source.filename(), upper);
}

TEST_F(TextureOverrideTest, DecodeCacheStaysWithinItsBudget) {
    std::vector<OverrideKey> keys;
    for (std::uint8_t i = 0; i < 3; ++i) {
        const std::vector<std::uint8_t> level = Bytes(64, i);
        AddOverride(level, 4, 4, Solid(4, 4, i));
        keys.push_back(KeyOf(level, 4, 4));
    }
    constexpr std::size_t kChain = 64 + 16 + 4;
    texture::Catalog catalog(packs_, 2 * kChain);
    ::testing::internal::CaptureStderr();
    const texture::Catalog::Chain first = catalog.Load(keys[0]);
    EXPECT_EQ(catalog.Load(keys[0]), first);
    catalog.Load(keys[1]);
    catalog.Load(keys[2]);
    EXPECT_EQ(catalog.cached_bytes(), 2 * kChain);
    EXPECT_NE(catalog.Load(keys[0]), first);
    const std::string log = ::testing::internal::GetCapturedStderr();
    EXPECT_EQ(std::count(log.begin(), log.end(), '\n'), 4);
}

TEST_F(TextureOverrideTest, UnreadableOverrideIsTriedOnce) {
    const std::vector<std::uint8_t> level = Bytes(64, 1);
    const OverrideKey key = KeyOf(level, 4, 4);
    std::ofstream(packs_ / texture::OverrideFileName(key)) << "not a png";
    texture::Catalog catalog(packs_, 1 << 20);
    ::testing::internal::CaptureStderr();
    EXPECT_EQ(catalog.Load(key), nullptr);
    EXPECT_EQ(catalog.Load(key), nullptr);
    const std::string log = ::testing::internal::GetCapturedStderr();
    EXPECT_EQ(std::count(log.begin(), log.end(), '\n'), 1);
    EXPECT_NE(log.find("override unreadable"), std::string::npos);
}

TEST(BackgroundWorkerTest, DropsOrWaitsWhenFull) {
    texture::BackgroundWorker worker("test-worker", 10);
    std::promise<void> release;
    std::shared_future<void> gate = release.get_future().share();
    std::atomic<int> ran{0};
    ASSERT_TRUE(worker.Post(
        [&] {
            gate.wait();
            ++ran;
        },
        8, texture::BackgroundWorker::WhenFull::kDrop));
    ASSERT_TRUE(worker.Post([&] { ++ran; }, 2, texture::BackgroundWorker::WhenFull::kDrop));
    EXPECT_FALSE(worker.Post([&] { ++ran; }, 1, texture::BackgroundWorker::WhenFull::kDrop));
    EXPECT_EQ(worker.dropped(), 1U);
    std::thread waiter([&] { worker.Post([&] { ++ran; }, 5, texture::BackgroundWorker::WhenFull::kWait); });
    release.set_value();
    waiter.join();
    worker.WaitIdle();
    EXPECT_EQ(ran.load(), 3);
}

}
}
