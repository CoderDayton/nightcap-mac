// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/instance/instance_lock.h"

#include <fcntl.h>
#include <gtest/gtest.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <filesystem>
#include <optional>
#include <thread>
#include <utility>

#include "fixtures.h"

namespace nightcap::instance {
namespace {

namespace fs = std::filesystem;
using testing::mode_of;
using testing::TempDir;

int exit_code(pid_t child) {
    int status = 0;
    while (::waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

TEST(InstanceLockTest, TakesTheLockAndMakesTheFilePrivate) {
    TempDir temp;
    const fs::path file = temp.path() / "instance.lock";
    const auto lock = InstanceLock::acquire(file);
    ASSERT_TRUE(lock) << lock.error().message;
    EXPECT_TRUE(lock->owned());
    EXPECT_EQ(lock->path(), file);
    EXPECT_EQ(mode_of(file), 0600u);
}

TEST(InstanceLockTest, ASecondAcquireIsNotOwned) {
    TempDir temp;
    const fs::path file = temp.path() / "instance.lock";
    const auto lock = InstanceLock::acquire(file);
    ASSERT_TRUE(lock && lock->owned());
    const auto second = InstanceLock::acquire(file);
    ASSERT_TRUE(second) << second.error().message;
    EXPECT_FALSE(second->owned());
    const pid_t child = ::fork();
    ASSERT_GE(child, 0);
    if (child == 0) {
        const auto in_child = InstanceLock::acquire(file);
        ::_exit(!in_child ? 2 : in_child->owned() ? 1 : 0);
    }
    EXPECT_EQ(exit_code(child), 0);
}

TEST(InstanceLockTest, AnOlderBuildsFlockAlsoKeepsItHeld) {
    TempDir temp;
    const fs::path file = temp.path() / "instance.lock";
    UniqueFd other(::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600));
    ASSERT_GE(other.get(), 0);
    ASSERT_EQ(::flock(other.get(), LOCK_EX | LOCK_NB), 0);
    const auto lock = InstanceLock::acquire(file);
    ASSERT_TRUE(lock) << lock.error().message;
    EXPECT_FALSE(lock->owned());
    ASSERT_EQ(::flock(other.get(), LOCK_UN), 0);
    const auto again = InstanceLock::acquire(file);
    ASSERT_TRUE(again) << again.error().message;
    EXPECT_TRUE(again->owned());
}

TEST(InstanceLockTest, ReleasedWhenTheObjectDies) {
    TempDir temp;
    const fs::path file = temp.path() / "instance.lock";
    {
        auto lock = InstanceLock::acquire(file);
        ASSERT_TRUE(lock && lock->owned());
        InstanceLock moved = std::move(*lock);
        EXPECT_TRUE(moved.owned());
        EXPECT_TRUE(*lock_held(file));
    }
    EXPECT_FALSE(*lock_held(file));
    const auto again = InstanceLock::acquire(file);
    ASSERT_TRUE(again);
    EXPECT_TRUE(again->owned());
    EXPECT_TRUE(fs::exists(file));
}

TEST(InstanceLockTest, ReleasedWhenTheOwnerExits) {
    TempDir temp;
    const fs::path file = temp.path() / "instance.lock";
    int ready[2];
    int release[2];
    ASSERT_EQ(::pipe(ready), 0);
    ASSERT_EQ(::pipe(release), 0);
    const pid_t child = ::fork();
    ASSERT_GE(child, 0);
    if (child == 0) {
        ::close(ready[0]);
        ::close(release[1]);
        const auto lock = InstanceLock::acquire(file);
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
    EXPECT_EQ(byte, 'y');
    EXPECT_TRUE(*lock_held(file));
    EXPECT_TRUE(*lock_held(file));
    const auto blocked = InstanceLock::acquire(file);
    ASSERT_TRUE(blocked);
    EXPECT_FALSE(blocked->owned());
    ::close(release[1]);
    EXPECT_EQ(exit_code(child), 0);
    ::close(ready[0]);
    EXPECT_FALSE(*lock_held(file));
}

TEST(InstanceLockTest, LockHeldNeverCreatesOrTakesTheLock) {
    TempDir temp;
    const fs::path file = temp.path() / "instance.lock";
    const auto missing = lock_held(file);
    ASSERT_TRUE(missing);
    EXPECT_FALSE(*missing);
    EXPECT_FALSE(fs::exists(file));
    {
        const auto lock = InstanceLock::acquire(file);
        ASSERT_TRUE(lock && lock->owned());
    }
    EXPECT_FALSE(*lock_held(file));
    EXPECT_FALSE(*lock_held(file));
    const auto lock = InstanceLock::acquire(file);
    ASSERT_TRUE(lock);
    EXPECT_TRUE(lock->owned());
}

TEST(InstanceLockTest, AcquireWithinWaitsForRelease) {
    TempDir temp;
    const fs::path file = temp.path() / "instance.lock";
    auto first = InstanceLock::acquire(file);
    ASSERT_TRUE(first && first->owned());
    std::optional<InstanceLock> holder(std::move(*first));
    std::thread release([&holder] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        holder.reset();
    });
    const auto waited = InstanceLock::acquire_within(file, std::chrono::seconds(5));
    release.join();
    ASSERT_TRUE(waited) << waited.error().message;
    EXPECT_TRUE(waited->owned());
}

TEST(InstanceLockTest, AcquireWithinGivesUp) {
    TempDir temp;
    const fs::path file = temp.path() / "instance.lock";
    const auto held = InstanceLock::acquire(file);
    ASSERT_TRUE(held && held->owned());
    const auto started = std::chrono::steady_clock::now();
    const auto waited = InstanceLock::acquire_within(file, std::chrono::milliseconds(250));
    ASSERT_TRUE(waited);
    EXPECT_FALSE(waited->owned());
    EXPECT_GE(std::chrono::steady_clock::now() - started, std::chrono::milliseconds(250));
}

TEST(InstanceLockTest, RefusesASymlink) {
    TempDir temp;
    testing::put(temp.path() / "target", "");
    fs::create_symlink(temp.path() / "target", temp.path() / "instance.lock");
    EXPECT_FALSE(InstanceLock::acquire(temp.path() / "instance.lock"));
    EXPECT_FALSE(lock_held(temp.path() / "instance.lock"));
}

}
}
