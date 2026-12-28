// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/roblox_cache.h"

#include <unistd.h>

#include <gtest/gtest.h>

#include <chrono>
#include <thread>

#include "support/environment.h"
#include "support/scratch.h"

namespace nightcap::runtime {
namespace {

namespace fs = std::filesystem;
using namespace std::chrono_literals;
using nightcap::test_support::MapEnvironment;
using nightcap::test_support::ScratchDir;
using nightcap::test_support::WriteFile;

class RobloxCacheTest : public ::testing::Test {
protected:
    void SetUp() override {
        WriteFile(root() / "rbx-storage/a", std::string(100, 'a'));
        WriteFile(root() / "rbx-storage/sub/b", std::string(50, 'b'));
        WriteFile(root() / "ContentProvider_x/c", std::string(40, 'c'));
        WriteFile(root() / "rbx-storage.db", std::string(10, 'd'));
        WriteFile(root() / "rbx-storage.db-wal", std::string(10, 'w'));
        WriteFile(root() / "rbx-storage.id", "12345");
        WriteFile(root() / "LocalStorage/appStorage.json", "{}");
        WriteFile(root() / "GlobalBasicSettings_13.xml", "<x/>");
        WriteFile(root() / "sounds/s.ogg", "s");
        WriteFile(outside() / "keep", std::string(1000, 'k'));
        fs::create_directory_symlink(outside(), root() / "ContentProvider_link");
        fs::create_directory_symlink(outside(), root() / "rbx-storage/linked");
    }

    fs::path root() const { return dir_.path() / "Library/Roblox"; }
    fs::path outside() const { return dir_.path() / "outside"; }
    fs::path lock_file() const { return dir_.path() / "state/in-use.lock"; }

    RobloxDataLock lock() const {
        Result<std::optional<RobloxDataLock>> held = AcquireRobloxDataLock(lock_file(), 0ms);
        EXPECT_TRUE(held && *held);
        return std::move(**held);
    }

    ScratchDir dir_;
};

TEST(RobloxDataPathsTest, NamesTheDataRootAndLock) {
    const Paths paths = Paths::FromEnvironment(MapEnvironment({{"HOME", "/home/u"}, {"NIGHTCAP_STATE_ROOT", "/s"}}));
    EXPECT_EQ(RobloxDataRoot(paths), "/home/u/Library/Roblox");
    EXPECT_EQ(RobloxDataLockPath(paths), "/s/in-use.lock");
    EXPECT_EQ(RobloxTemporaryRoot(paths), "/home/u/.cache/nightcap/player");
    EXPECT_EQ(StudioTemporaryRoot(paths), "/home/u/.cache/nightcap/studio");
    EXPECT_EQ(StudioHome(paths), "/home/u/.local/share/nightcap/studio/mac-home");
}

TEST(RobloxDataPathsTest, ResolvesASymlinkedStudioHome) {
    const ScratchDir dir;
    fs::create_directories(dir.path() / "real");
    fs::create_directory_symlink(dir.path() / "real", dir.path() / "link");
    const Paths paths =
        Paths::FromEnvironment(MapEnvironment({{"NIGHTCAP_DATA_ROOT", (dir.path() / "link").string()}}));
    EXPECT_EQ(ResolvedStudioHome(paths), StudioHome(paths));
    fs::create_directories(StudioHome(paths));
    EXPECT_EQ(ResolvedStudioHome(paths), fs::canonical(dir.path() / "real") / "studio/mac-home");
}

TEST_F(RobloxCacheTest, CountsOnlyTheCache) { EXPECT_EQ(RobloxCacheBytes(root()), 210u); }

TEST_F(RobloxCacheTest, MissingRootIsEmpty) { EXPECT_EQ(RobloxCacheBytes(dir_.path() / "absent"), 0u); }

TEST_F(RobloxCacheTest, ClearRemovesTheCacheAndKeepsTheRest) {
    const RobloxDataLock held = lock();
    const Result<std::uintmax_t> cleared = ClearRobloxCache(held, root());
    ASSERT_TRUE(cleared) << cleared.error().message;
    EXPECT_EQ(*cleared, 210u);
    EXPECT_TRUE(fs::is_directory(root() / "rbx-storage"));
    EXPECT_TRUE(fs::is_empty(root() / "rbx-storage"));
    EXPECT_FALSE(fs::exists(root() / "ContentProvider_x"));
    EXPECT_FALSE(fs::exists(root() / "rbx-storage.db"));
    EXPECT_FALSE(fs::exists(root() / "rbx-storage.db-wal"));
    EXPECT_TRUE(fs::exists(root() / "rbx-storage.id"));
    EXPECT_TRUE(fs::exists(root() / "LocalStorage/appStorage.json"));
    EXPECT_TRUE(fs::exists(root() / "GlobalBasicSettings_13.xml"));
    EXPECT_TRUE(fs::exists(root() / "sounds/s.ogg"));
    EXPECT_TRUE(fs::is_symlink(root() / "ContentProvider_link"));
    EXPECT_TRUE(fs::exists(outside() / "keep"));
    EXPECT_EQ(RobloxCacheBytes(root()), 0u);
}

TEST_F(RobloxCacheTest, ALinkedIndexFileIsRemovedButNotItsTarget) {
    fs::remove(root() / "rbx-storage.db-wal");
    WriteFile(outside() / "wal", "w");
    fs::create_symlink(outside() / "wal", root() / "rbx-storage.db-wal");
    const RobloxDataLock held = lock();
    ASSERT_TRUE(ClearRobloxCache(held, root()));
    EXPECT_FALSE(fs::exists(fs::symlink_status(root() / "rbx-storage.db-wal")));
    EXPECT_EQ(test_support::ReadFile(outside() / "wal"), "w");
}

TEST_F(RobloxCacheTest, UnreadableFolderIsSkipped) {
    if (::geteuid() == 0) GTEST_SKIP() << "root reads everything";
    WriteFile(root() / "rbx-storage/locked/x", std::string(500, 'x'));
    fs::permissions(root() / "rbx-storage/locked", fs::perms::none);
    EXPECT_EQ(RobloxCacheBytes(root()), 210u);
    fs::permissions(root() / "rbx-storage/locked", fs::perms::owner_all);
}

TEST_F(RobloxCacheTest, LinkedStorageIsNotCleared) {
    fs::remove_all(root() / "rbx-storage");
    fs::create_directory_symlink(outside(), root() / "rbx-storage");
    const RobloxDataLock held = lock();
    const Result<std::uintmax_t> cleared = ClearRobloxCache(held, root());
    ASSERT_FALSE(cleared);
    EXPECT_NE(cleared.error().message.find("is a link, so it was not cleared"), std::string::npos);
    EXPECT_TRUE(fs::exists(outside() / "keep"));
    EXPECT_TRUE(fs::exists(root() / "ContentProvider_x"));
}

TEST_F(RobloxCacheTest, OnlyEmptyContentProvidersAreRemoved) {
    fs::create_directory(root() / "ContentProvider_1");
    fs::create_directory(root() / "empty");
    RemoveEmptyContentProviders(root());
    EXPECT_FALSE(fs::exists(root() / "ContentProvider_1"));
    EXPECT_TRUE(fs::exists(root() / "ContentProvider_x/c"));
    EXPECT_TRUE(fs::is_symlink(root() / "ContentProvider_link"));
    EXPECT_TRUE(fs::exists(root() / "empty"));
    RemoveEmptyContentProviders(dir_.path() / "absent");
}

TEST_F(RobloxCacheTest, LockIsExclusive) {
    const RobloxDataLock held = lock();
    const Result<std::optional<RobloxDataLock>> second = AcquireRobloxDataLock(lock_file(), 0ms);
    ASSERT_TRUE(second);
    EXPECT_FALSE(second->has_value());
}

TEST_F(RobloxCacheTest, WaitsForAHolderThatLetsGo) {
    std::optional<RobloxDataLock> holder = lock();
    std::thread release([&holder] {
        std::this_thread::sleep_for(300ms);
        holder.reset();
    });
    const Result<std::optional<RobloxDataLock>> waited = AcquireRobloxDataLock(lock_file(), 5s);
    release.join();
    ASSERT_TRUE(waited);
    EXPECT_TRUE(waited->has_value());
}

TEST_F(RobloxCacheTest, GivesUpAfterTheWait) {
    const RobloxDataLock held = lock();
    const auto started = std::chrono::steady_clock::now();
    const Result<std::optional<RobloxDataLock>> waited = AcquireRobloxDataLock(lock_file(), 200ms);
    ASSERT_TRUE(waited);
    EXPECT_FALSE(waited->has_value());
    EXPECT_GE(std::chrono::steady_clock::now() - started, 150ms);
}

}
}
