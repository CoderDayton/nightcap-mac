// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/surface_commits.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <thread>

namespace nightcap::graphics {
namespace {

using namespace std::chrono_literals;

// A commit from the SDL thread must not land inside a present's requests.
TEST(SurfaceCommits, ACommitWaitsForThePresentInProgress) {
    SurfaceCommits commits;
    std::promise<void> presenting;
    std::promise<void> finish;
    std::atomic<bool> presented{false};
    std::thread present([&] {
        const SurfaceCommits::Hold hold = commits.ForPresent();
        presenting.set_value();
        finish.get_future().wait();
        presented = true;
    });
    presenting.get_future().wait();
    std::thread release([&] {
        std::this_thread::sleep_for(10ms);
        finish.set_value();
    });
    const SurfaceCommits::Hold hold = commits.ForCommit(5s);
    EXPECT_TRUE(hold.held());
    EXPECT_TRUE(presented);
    release.join();
    present.join();
}

TEST(SurfaceCommits, APresentWaitsForTheCommitInProgress) {
    SurfaceCommits commits;
    std::atomic<bool> committed{false};
    std::future<void> present;
    {
        const SurfaceCommits::Hold hold = commits.ForCommit();
        ASSERT_TRUE(hold.held());
        present = std::async(std::launch::async, [&] {
            const SurfaceCommits::Hold presenting = commits.ForPresent();
            EXPECT_TRUE(committed);
        });
        std::this_thread::sleep_for(10ms);
        committed = true;
    }
    present.get();
}

// A present stuck behind the compositor can't hold the SDL thread for longer than the wait.
TEST(SurfaceCommits, ACommitGoesAheadAfterItsWait) {
    SurfaceCommits commits;
    std::promise<void> presenting;
    std::promise<void> finish;
    std::thread present([&] {
        const SurfaceCommits::Hold hold = commits.ForPresent();
        presenting.set_value();
        finish.get_future().wait();
    });
    presenting.get_future().wait();
    const auto start = std::chrono::steady_clock::now();
    {
        const SurfaceCommits::Hold hold = commits.ForCommit(20ms);
        EXPECT_FALSE(hold.held());
    }
    EXPECT_LT(std::chrono::steady_clock::now() - start, 1s);
    finish.set_value();
    present.join();
}

// SDL can call back into code that commits again while the outer call holds the lock.
TEST(SurfaceCommits, AHoldInsideAHoldOnOneThreadPassesThrough) {
    SurfaceCommits commits;
    const SurfaceCommits::Hold outer = commits.ForCommit();
    ASSERT_TRUE(outer.held());
    const auto start = std::chrono::steady_clock::now();
    {
        const SurfaceCommits::Hold inner = commits.ForCommit(1s);
        EXPECT_FALSE(inner.held());
    }
    EXPECT_LT(std::chrono::steady_clock::now() - start, 500ms);
    EXPECT_TRUE(outer.held());
    // The outer hold still excludes other threads.
    std::async(std::launch::async, [&] { EXPECT_FALSE(commits.ForCommit(10ms).held()); }).get();
}

}
}
