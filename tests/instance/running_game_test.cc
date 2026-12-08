// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/instance/running_game.h"

#include <gtest/gtest.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "nightcap/instance/instance_lock.h"
#include "fixtures.h"

namespace nightcap::instance {
namespace {

namespace fs = std::filesystem;
using testing::TempDir;

class RunningGameTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto made = InstanceDir::at(temp_.path() / "instance");
        ASSERT_TRUE(made) << made.error().message;
        dir_.emplace(std::move(*made));
    }

    TempDir temp_;
    std::optional<InstanceDir> dir_;
};

struct FakeOwner {
    std::mutex mutex;
    std::optional<InstanceLock> lock;

    void release() {
        std::lock_guard<std::mutex> hold(mutex);
        lock.reset();
    }
};

TEST_F(RunningGameTest, NothingRunning) {
    const GameProbe probe = probe_game(*dir_);
    EXPECT_EQ(probe.state, GameState::kNotRunning);
    EXPECT_FALSE(probe.description);
    EXPECT_TRUE(stop_game(*dir_, std::chrono::milliseconds(100)));
    const Result<void> restarted = restart_game(*dir_, std::chrono::milliseconds(100));
    ASSERT_FALSE(restarted);
    EXPECT_EQ(restarted.error().message, "Nightcap is not running");
}

TEST_F(RunningGameTest, RunningWithADescription) {
    auto lock = InstanceLock::acquire(dir_->lock_path());
    ASSERT_TRUE(lock && lock->owned());
    auto channel = Channel::start(*dir_, {});
    ASSERT_TRUE(channel) << channel.error().message;
    const GameProbe probe = probe_game(*dir_);
    ASSERT_EQ(probe.state, GameState::kRunning);
    ASSERT_TRUE(probe.description);
    EXPECT_EQ(probe.description->pid, ::getpid());
}

TEST_F(RunningGameTest, UnreachableWhenTheOwnerHasNoChannel) {
    int ready[2];
    int release[2];
    ASSERT_EQ(::pipe(ready), 0);
    ASSERT_EQ(::pipe(release), 0);
    const pid_t child = ::fork();
    ASSERT_GE(child, 0);
    if (child == 0) {
        ::close(ready[0]);
        ::close(release[1]);
        const auto lock = InstanceLock::acquire(dir_->lock_path());
        const char byte = lock && lock->owned() ? 'y' : 'n';
        (void)!::write(ready[1], &byte, 1);
        char ignored;
        (void)!::read(release[0], &ignored, 1);
        ::_exit(0);
    }
    ::close(ready[1]);
    ::close(release[0]);
    char byte = 0;
    ASSERT_EQ(::read(ready[0], &byte, 1), 1);
    ASSERT_EQ(byte, 'y');
    EXPECT_EQ(probe_game(*dir_).state, GameState::kUnreachable);
    const Result<void> stopped = stop_game(*dir_, std::chrono::milliseconds(100));
    ASSERT_FALSE(stopped);
    EXPECT_EQ(stopped.error().message, "Nightcap is running where Settings cannot reach it");
    const Result<void> restarted = restart_game(*dir_, std::chrono::milliseconds(100));
    ASSERT_FALSE(restarted);
    EXPECT_EQ(restarted.error().message, "Nightcap is running where Settings cannot reach it");
    ::close(release[1]);
    int status = 0;
    ::waitpid(child, &status, 0);
    ::close(ready[0]);
    EXPECT_EQ(probe_game(*dir_).state, GameState::kNotRunning);
}

TEST_F(RunningGameTest, RestartWaitsForAReplacementWithANewPid) {
    int go[2];
    int finish[2];
    ASSERT_EQ(::pipe(go), 0);
    ASSERT_EQ(::pipe(finish), 0);
    const pid_t replacement = ::fork();
    ASSERT_GE(replacement, 0);
    if (replacement == 0) {
        ::close(go[1]);
        ::close(finish[1]);
        char byte;
        if (::read(go[0], &byte, 1) != 1) ::_exit(2);
        auto lock = InstanceLock::acquire_within(dir_->lock_path(), std::chrono::seconds(5));
        if (!lock || !lock->owned()) ::_exit(3);
        auto channel = Channel::start(*dir_, {});
        if (!channel) ::_exit(4);
        (void)!::read(finish[0], &byte, 1);
        (*channel)->stop();
        ::_exit(0);
    }
    ::close(go[0]);
    ::close(finish[0]);
    auto owner = std::make_shared<FakeOwner>();
    auto lock = InstanceLock::acquire(dir_->lock_path());
    EXPECT_TRUE(lock && lock->owned());
    if (lock) owner->lock.emplace(std::move(*lock));
    ChannelOptions options;
    const int go_write = go[1];
    options.on_restart = [owner, go_write]() -> Result<void> {
        const char byte = 'g';
        (void)!::write(go_write, &byte, 1);
        owner->release();
        return {};
    };
    auto channel = Channel::start(*dir_, std::move(options));
    EXPECT_TRUE(channel) << channel.error().message;
    const Result<void> restarted = restart_game(*dir_, std::chrono::seconds(5));
    EXPECT_TRUE(restarted) << restarted.error().message;
    const Result<RunningDescription> description = describe(*dir_);
    EXPECT_TRUE(description) << description.error().message;
    if (description) {
        EXPECT_EQ(description->pid, replacement);
    }
    if (channel) (*channel)->stop();
    ::close(finish[1]);
    ::close(go[1]);
    int status = 0;
    ASSERT_EQ(::waitpid(replacement, &status, 0), replacement);
    ASSERT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 0);
}

TEST_F(RunningGameTest, RestartTimesOutWhenNothingComesBack) {
    auto lock = InstanceLock::acquire(dir_->lock_path());
    ASSERT_TRUE(lock && lock->owned());
    ChannelOptions options;
    options.on_restart = []() -> Result<void> { return {}; };
    auto channel = Channel::start(*dir_, std::move(options));
    ASSERT_TRUE(channel) << channel.error().message;
    const auto started = std::chrono::steady_clock::now();
    const Result<void> restarted = restart_game(*dir_, std::chrono::milliseconds(500));
    ASSERT_FALSE(restarted);
    EXPECT_EQ(restarted.error().message, "Nightcap did not come back within 1 seconds");
    EXPECT_GE(std::chrono::steady_clock::now() - started, std::chrono::milliseconds(500));
}

TEST_F(RunningGameTest, StopTimesOutWhenTheGameStays) {
    auto lock = InstanceLock::acquire(dir_->lock_path());
    ASSERT_TRUE(lock && lock->owned());
    auto channel = Channel::start(*dir_, {});
    ASSERT_TRUE(channel) << channel.error().message;
    const auto started = std::chrono::steady_clock::now();
    const Result<void> stopped = stop_game(*dir_, std::chrono::milliseconds(200));
    ASSERT_FALSE(stopped);
    EXPECT_EQ(stopped.error().message, "Nightcap did not close within 1 seconds. If it closes later, start it again");
    EXPECT_GE(std::chrono::steady_clock::now() - started, std::chrono::milliseconds(200));
    EXPECT_TRUE(*lock_held(dir_->lock_path()));
}

TEST_F(RunningGameTest, WaitingForTheEndReturnsOnceTheLockStaysFree) {
    auto acquired = InstanceLock::acquire(dir_->lock_path());
    ASSERT_TRUE(acquired && acquired->owned());
    std::optional<InstanceLock> lock(std::move(*acquired));
    const auto started = std::chrono::steady_clock::now();
    std::thread owner([&lock] {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        lock.reset();
    });
    wait_for_game_end(*dir_, std::chrono::milliseconds(20), 3);
    owner.join();
    EXPECT_GE(std::chrono::steady_clock::now() - started, std::chrono::milliseconds(240));
}

TEST_F(RunningGameTest, WaitingForTheEndSitsThroughARestart) {
    auto acquired = InstanceLock::acquire(dir_->lock_path());
    ASSERT_TRUE(acquired && acquired->owned());
    std::optional<InstanceLock> lock(std::move(*acquired));
    std::atomic<bool> ended{false};
    std::thread waiter([&] {
        wait_for_game_end(*dir_, std::chrono::milliseconds(100), 3);
        ended = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    lock.reset();
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    auto taken = InstanceLock::acquire(dir_->lock_path());
    ASSERT_TRUE(taken && taken->owned());
    std::optional<InstanceLock> replacement(std::move(*taken));
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    EXPECT_FALSE(ended) << "a restart's gap counted as the end";
    replacement.reset();
    waiter.join();
    EXPECT_TRUE(ended);
}

}
}
