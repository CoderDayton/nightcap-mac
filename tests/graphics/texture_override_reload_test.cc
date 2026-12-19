// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "texture_override_fixture.h"

namespace nightcap::graphics {
namespace {

namespace fs = std::filesystem;
using testing::Bytes;
using testing::FakeTarget;
using testing::Snapshot;
using testing::Solid;
using testing::TextureOverrideTest;

bool Eventually(const std::function<bool()>& done) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < until) {
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return done();
}

TEST_F(TextureOverrideTest, ARescanReportsWhatChangedAndForgetsOldPixels) {
    const std::vector<std::uint8_t> kept = Bytes(64, 1);
    const std::vector<std::uint8_t> edited = Bytes(64, 2);
    const std::vector<std::uint8_t> gone = Bytes(64, 3);
    AddOverride(kept, 4, 4, Solid(4, 4, 1));
    AddOverride(edited, 4, 4, Solid(4, 4, 2));
    AddOverride(gone, 4, 4, Solid(4, 4, 3));
    texture::Catalog catalog(packs_, std::size_t{1} << 20);
    ASSERT_EQ(catalog.Load(KeyOf(edited, 4, 4))->front().pixels.front(), 2);

    const std::vector<std::uint8_t> added = Bytes(64, 4);
    AddOverride(added, 8, 8, Solid(8, 8, 4));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    AddOverride(edited, 4, 4, Solid(4, 4, 5));
    fs::remove(packs_ / texture::OverrideFileName(KeyOf(gone, 4, 4)));
    const texture::CatalogChange change = catalog.Rescan();

    EXPECT_EQ(change.added, std::vector{KeyOf(added, 8, 8)});
    EXPECT_EQ(change.changed, std::vector{KeyOf(edited, 4, 4)});
    EXPECT_EQ(change.removed, std::vector{KeyOf(gone, 4, 4)});
    EXPECT_TRUE(catalog.HasSize(8, 8));
    EXPECT_EQ(catalog.Load(KeyOf(edited, 4, 4))->front().pixels.front(), 5);
    EXPECT_FALSE(catalog.Find(KeyOf(gone, 4, 4)));
    EXPECT_TRUE(catalog.Rescan().empty());
}

TEST_F(TextureOverrideTest, ALoadedTextureFollowsTheFolderWhileRunning) {
    const std::vector<std::uint8_t> other = Bytes(64, 10);
    const std::vector<std::uint8_t> level = Bytes(64, 11);
    AddOverride(other, 4, 4, Solid(4, 4, 1));
    TextureOverrideOptions options;
    options.prefetch = false;
    options.watch = true;
    options.unused_report_after = std::chrono::hours(1);
    const TextureOverrides overrides(packs_, {}, options);
    auto target = std::make_shared<FakeTarget>();
    const auto session = overrides.Attach({TexelLayout::kRgba8, 4, 4, 1}, target);
    ASSERT_NE(session, nullptr);
    session->LevelZeroUploaded(Snapshot(level, 16));
    overrides.WaitIdle();
    const auto shows = [&] {
        const std::lock_guard guard(target->lock);
        return target->shows.size();
    };
    const auto shown_value = [&] {
        const std::lock_guard guard(target->lock);
        return target->shows.back().levels.front().pixels.front();
    };
    ASSERT_EQ(shows(), 0U);

    AddOverride(level, 4, 4, Solid(4, 4, 7));
    ASSERT_TRUE(Eventually([&] { return shows() == 1; }));
    EXPECT_EQ(shown_value(), 7);

    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    AddOverride(level, 4, 4, Solid(4, 4, 9));
    ASSERT_TRUE(Eventually([&] { return shows() == 2; }));
    EXPECT_EQ(shown_value(), 9);

    fs::remove(packs_ / texture::OverrideFileName(KeyOf(level, 4, 4)));
    EXPECT_TRUE(Eventually([&] {
        const std::lock_guard guard(target->lock);
        return target->hides == 1;
    }));
}

TEST_F(TextureOverrideTest, AReplacedFolderIsStillWatched) {
    const std::vector<std::uint8_t> level = Bytes(64, 12);
    AddOverride(Bytes(64, 13), 4, 4, Solid(4, 4, 1));
    TextureOverrideOptions options;
    options.prefetch = false;
    options.watch = true;
    options.unused_report_after = std::chrono::hours(1);
    const TextureOverrides overrides(packs_, {}, options);
    auto target = std::make_shared<FakeTarget>();
    const auto session = overrides.Attach({TexelLayout::kRgba8, 4, 4, 1}, target);
    ASSERT_NE(session, nullptr);
    session->LevelZeroUploaded(Snapshot(level, 16));
    overrides.WaitIdle();

    const fs::path old_pack = packs_.parent_path() / "old-pack";
    fs::rename(packs_, old_pack);
    fs::create_directories(packs_);
    AddOverride(level, 4, 4, Solid(4, 4, 6));
    EXPECT_TRUE(Eventually([&] {
        const std::lock_guard guard(target->lock);
        return !target->shows.empty() && target->shows.back().levels.front().pixels.front() == 6;
    }));

    fs::remove_all(packs_);
    fs::create_directories(packs_);
    AddOverride(level, 4, 4, Solid(4, 4, 8));
    EXPECT_TRUE(Eventually([&] {
        const std::lock_guard guard(target->lock);
        return target->shows.back().levels.front().pixels.front() == 8;
    }));
}

TEST_F(TextureOverrideTest, TheReportSaysWhyAFileShowsNowhere) {
    const std::vector<std::uint8_t> level = Bytes(64, 20);
    AddOverride(Bytes(64, 21), 4, 4, Solid(4, 4, 1));
    AddOverride(Bytes(256, 22), 8, 8, Solid(16, 16, 2));
    AddOverride(level, 4, 4, Solid(4, 4, 3));
    TextureOverrideOptions options;
    options.prefetch = false;
    options.watch = true;
    options.unused_report_after = std::chrono::milliseconds(300);
    ::testing::internal::CaptureStderr();
    {
        const TextureOverrides overrides(packs_, {}, options);
        auto target = std::make_shared<FakeTarget>();
        const auto session = overrides.Attach({TexelLayout::kRgba8, 4, 4, 1}, target);
        session->LevelZeroUploaded(Snapshot(level, 16));
        overrides.WaitIdle();
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        overrides.WaitIdle();
    }
    const std::string log = ::testing::internal::GetCapturedStderr();
    EXPECT_NE(log.find("no 8x8 texture is loaded"), std::string::npos) << log;
    EXPECT_NE(
        log.find("1 4x4 textures are loaded, none with hash " + texture::HashName(KeyOf(Bytes(64, 21), 4, 4).hash)),
        std::string::npos)
        << log;
    EXPECT_EQ(log.find("unused: " + (packs_ / texture::OverrideFileName(KeyOf(level, 4, 4))).string()),
              std::string::npos)
        << log;
}

}
}
