// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <utility>
#include <string>
#include <thread>
#include <vector>

#include "texture_override_fixture.h"

namespace nightcap::graphics {
namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using testing::Bytes;
using testing::FakeTarget;
using testing::Snapshot;
using testing::Solid;
using testing::TextureOverrideTest;

double MsSince(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

TEST_F(TextureOverrideTest, FirstUseWaitsForThePendingMatch) {
    const std::vector<std::uint8_t> level = Bytes(64, 1);
    AddOverride(level, 4, 4, Solid(4, 4, 1));
    const TextureOverrides overrides(packs_, {});
    auto target = std::make_shared<FakeTarget>();
    std::promise<void> release;
    target->gate = release.get_future().share();
    auto session = overrides.Attach({TexelLayout::kRgba8, 4, 4, 1}, target);
    session->LevelZeroUploaded(Snapshot(level, 16));
    EXPECT_TRUE(session->MatchPending());
    std::thread releaser([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        release.set_value();
    });
    EXPECT_TRUE(session->ResolveBeforeUse());
    {
        const std::lock_guard guard(target->lock);
        EXPECT_EQ(target->shows.size(), 1U);
    }
    releaser.join();
    EXPECT_FALSE(session->MatchPending());
    const FirstUseStats stats = overrides.first_use_stats();
    EXPECT_EQ(stats.waits, 1U);
    EXPECT_EQ(stats.timeouts, 0U);
    EXPECT_GE(stats.waited_ns, 10'000'000U);
    EXPECT_TRUE(session->ResolveBeforeUse());
    EXPECT_EQ(overrides.first_use_stats().waits, 1U);
}

TEST_F(TextureOverrideTest, FirstUseWaitIsBoundedPerFrameAndLoggedOncePerTexture) {
    const std::vector<std::uint8_t> level = Bytes(64, 1);
    AddOverride(level, 4, 4, Solid(4, 4, 1));
    TextureOverrideOptions options;
    options.first_use_wait_per_frame = std::chrono::milliseconds(30);
    options.prefetch = false;
    const TextureOverrides overrides(packs_, {}, options);
    auto target = std::make_shared<FakeTarget>();
    std::promise<void> release;
    target->gate = release.get_future().share();
    auto first = overrides.Attach({TexelLayout::kRgba8, 4, 4, 1}, target);
    auto second = overrides.Attach({TexelLayout::kRgba8, 4, 4, 1}, std::make_shared<FakeTarget>());
    first->LevelZeroUploaded(Snapshot(level, 16));
    second->LevelZeroUploaded(Snapshot(level, 16));

    ::testing::internal::CaptureStderr();
    auto start = Clock::now();
    EXPECT_FALSE(first->ResolveBeforeUse());
    const double waited = MsSince(start);
    EXPECT_GE(waited, 29.0);
    EXPECT_LT(waited, 500.0);
    start = Clock::now();
    EXPECT_FALSE(second->ResolveBeforeUse());
    EXPECT_FALSE(first->ResolveBeforeUse());
    EXPECT_LT(MsSince(start), 10.0);
    const std::string log = ::testing::internal::GetCapturedStderr();
    std::size_t warnings = 0;
    for (std::size_t at = log.find("was drawn"); at != std::string::npos; at = log.find("was drawn", at + 1))
        ++warnings;
    EXPECT_EQ(warnings, 2U) << log;
    EXPECT_EQ(overrides.first_use_stats().timeouts, 3U);

    overrides.NewFrame();
    release.set_value();
    EXPECT_TRUE(first->ResolveBeforeUse());
    EXPECT_TRUE(second->ResolveBeforeUse());
    const std::lock_guard guard(target->lock);
    EXPECT_EQ(target->shows.size(), 1U);
}

TEST_F(TextureOverrideTest, SizesNoOverrideNamesAreNeverPending) {
    const std::vector<std::uint8_t> level = Bytes(64, 1);
    AddOverride(level, 4, 4, Solid(4, 4, 1));
    const TextureOverrides overrides(packs_, dumps_);
    auto session = overrides.Attach({TexelLayout::kRgba8, 8, 8, 1}, std::make_shared<FakeTarget>());
    ASSERT_NE(session, nullptr);
    session->LevelZeroUploaded(Snapshot(Bytes(256, 2), 32));
    EXPECT_FALSE(session->MatchPending());
    EXPECT_TRUE(session->ResolveBeforeUse());
    overrides.WaitIdle();
    EXPECT_EQ(overrides.first_use_stats().waits, 0U);
}

TEST(TexturePrefetchOrder, NewestFirstThenSmallest) {
    const auto now = fs::file_time_type::clock::now();
    const auto older = now - std::chrono::hours(1);
    const std::vector<texture::PrefetchCandidate> candidates{
        {{1, 4, 4}, older, 10}, {{2, 4, 4}, now, 900}, {{3, 4, 4}, now, 20}, {{4, 4, 4}, older, 5}};
    const std::vector<OverrideKey> order = texture::PrefetchOrder(candidates);
    ASSERT_EQ(order.size(), 4U);
    EXPECT_EQ(order[0].hash, 3U);
    EXPECT_EQ(order[1].hash, 2U);
    EXPECT_EQ(order[2].hash, 4U);
    EXPECT_EQ(order[3].hash, 1U);
}

TEST_F(TextureOverrideTest, PrefetchFollowsTheOrderAndStopsAtTheBudget) {
    std::vector<OverrideKey> keys;
    const auto now = fs::file_time_type::clock::now();
    for (std::uint8_t i = 0; i < 3; ++i) {
        const std::vector<std::uint8_t> level = Bytes(64, i);
        AddOverride(level, 4, 4, Solid(4, 4, i));
        keys.push_back(KeyOf(level, 4, 4));
        fs::last_write_time(packs_ / texture::OverrideFileName(keys.back()), now - std::chrono::minutes(i));
    }
    constexpr std::size_t kChain = 64 + 16 + 4;
    texture::Catalog catalog(packs_, 2 * kChain + 10);
    ASSERT_EQ(catalog.prefetch_order(), keys);
    ::testing::internal::CaptureStderr();
    EXPECT_TRUE(catalog.Prefetch(keys[0]));
    EXPECT_TRUE(catalog.Prefetch(keys[1]));
    EXPECT_FALSE(catalog.Prefetch(keys[2]));
    EXPECT_EQ(catalog.cached_bytes(), 2 * kChain);
    const texture::Catalog::Chain chain = catalog.Load(keys[0]);
    ASSERT_NE(chain, nullptr);
    EXPECT_EQ(chain->size(), 3U);
    EXPECT_EQ(::testing::internal::GetCapturedStderr(), "");
}

TEST_F(TextureOverrideTest, PrefetchSkipsAnOverrideThatDoesNotFitAndKeepsGoing) {
    std::vector<std::vector<std::uint8_t>> levels;
    const auto now = fs::file_time_type::clock::now();
    for (std::uint8_t i = 0; i < 3; ++i) {
        levels.push_back(Bytes(64, static_cast<std::uint8_t>(20 + i)));
        AddOverride(levels.back(), 4, 4, i == 1 ? Solid(8, 8, i) : Solid(4, 4, i));
        fs::last_write_time(packs_ / texture::OverrideFileName(KeyOf(levels.back(), 4, 4)),
                            now - std::chrono::minutes(i));
    }
    TextureOverrideOptions options;
    options.decode_cache_bytes = 200;
    const TextureOverrides overrides(packs_, {}, options);
    overrides.WaitPrefetched();
    EXPECT_EQ(overrides.decoded_cache_bytes(), 2U * 84U);
}

int ThreadsNamed(const std::string& name) {
    int count = 0;
    for (const fs::directory_entry& task : fs::directory_iterator("/proc/self/task")) {
        std::ifstream comm(task.path() / "comm");
        std::string line;
        std::getline(comm, line);
        count += line == name ? 1 : 0;
    }
    return count;
}

// A joined thread can stay listed for a moment after join() returns.
bool OverrideThreadsGone() {
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    while (ThreadsNamed("nightcap-textur") + ThreadsNamed("nightcap-dump") > 0) {
        if (Clock::now() > deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

TEST_F(TextureOverrideTest, StartsOnlyTheThreadsItsFeaturesNeed) {
    TextureOverrideOptions options;
    options.prefetch = false;
    const auto threads = [&](const fs::path& pack, const fs::path& dump) {
        EXPECT_TRUE(OverrideThreadsGone());
        const TextureOverrides overrides(pack, dump, options);
        return std::pair(ThreadsNamed("nightcap-textur"), ThreadsNamed("nightcap-dump"));
    };
    EXPECT_EQ(threads({}, {}), std::pair(0, 0));
    EXPECT_EQ(threads(packs_, {}), std::pair(0, 0));
    EXPECT_EQ(threads({}, dumps_), std::pair(1, 1));
    AddOverride(Bytes(64, 1), 4, 4, Solid(4, 4, 1));
    EXPECT_EQ(threads(packs_, {}), std::pair(1, 0));
    EXPECT_EQ(threads(packs_, dumps_), std::pair(1, 1));
    EXPECT_EQ(threads({}, {}), std::pair(0, 0));
}

TEST_F(TextureOverrideTest, AFullMatchQueueNeverBlocksTheUploadAndLosesNoMatch) {
    std::vector<std::vector<std::uint8_t>> levels;
    for (std::uint8_t i = 0; i < 3; ++i) {
        levels.push_back(Bytes(64, static_cast<std::uint8_t>(40 + i)));
        AddOverride(levels.back(), 4, 4, Solid(4, 4, i));
    }
    TextureOverrideOptions options;
    options.pending_match_bytes = 64;
    options.prefetch = false;
    const TextureOverrides overrides(packs_, {}, options);
    std::vector<std::shared_ptr<FakeTarget>> targets;
    std::vector<std::unique_ptr<TextureOverrideSession>> sessions;
    for (int i = 0; i < 3; ++i) {
        targets.push_back(std::make_shared<FakeTarget>());
        sessions.push_back(overrides.Attach({TexelLayout::kRgba8, 4, 4, 1}, targets.back()));
    }
    std::promise<void> release;
    targets[0]->gate = release.get_future().share();
    std::future<void> entered = targets[0]->entered.get_future();
    std::future<void> uploads = std::async(std::launch::async, [&] {
        sessions[0]->LevelZeroUploaded(Snapshot(levels[0], 16));
        ASSERT_EQ(entered.wait_for(std::chrono::seconds(10)), std::future_status::ready);
        for (int round = 0; round < 3; ++round) {
            sessions[1]->LevelZeroUploaded(Snapshot(levels[1], 16));
            sessions[2]->LevelZeroUploaded(Snapshot(levels[2], 16));
        }
    });
    EXPECT_EQ(uploads.wait_for(std::chrono::seconds(5)), std::future_status::ready);
    EXPECT_TRUE(sessions[2]->MatchPending());
    release.set_value();
    uploads.wait();
    EXPECT_TRUE(sessions[2]->ResolveBeforeUse());
    overrides.WaitIdle();
    for (const auto& target : targets) {
        const std::lock_guard guard(target->lock);
        EXPECT_EQ(target->shows.size(), 1U);
    }
    EXPECT_FALSE(sessions[1]->MatchPending());
    EXPECT_FALSE(sessions[2]->MatchPending());
}

TEST_F(TextureOverrideTest, PrefetchedOverridesShowWithoutADecode) {
    const std::vector<std::uint8_t> level = Bytes(64, 3);
    AddOverride(level, 4, 4, Solid(4, 4, 9));
    const TextureOverrides overrides(packs_, {});
    overrides.WaitPrefetched();
    EXPECT_EQ(overrides.decoded_cache_bytes(), 84U);
    auto target = std::make_shared<FakeTarget>();
    auto session = overrides.Attach({TexelLayout::kRgba8, 4, 4, 3}, target);
    ::testing::internal::CaptureStderr();
    session->LevelZeroUploaded(Snapshot(level, 16));
    EXPECT_TRUE(session->ResolveBeforeUse());
    const std::string log = ::testing::internal::GetCapturedStderr();
    EXPECT_EQ(log.find("override loaded"), std::string::npos) << log;
    const std::lock_guard guard(target->lock);
    ASSERT_EQ(target->shows.size(), 1U);
    EXPECT_EQ(target->shows[0].levels.size(), 3U);
}

}
}
