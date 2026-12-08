// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/auth/private_file.h"

#include <fcntl.h>
#include <gtest/gtest.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <filesystem>
#include <string>

#include "fixtures.h"

namespace nightcap::auth {
namespace {

namespace fs = std::filesystem;
using testing::put;
using testing::slurp;
using testing::TempDir;

constexpr fs::perms kPrivate = fs::perms::owner_read | fs::perms::owner_write;

unsigned mode_of(const fs::path& path) {
    struct stat info{};
    EXPECT_EQ(::lstat(path.c_str(), &info), 0) << path;
    return info.st_mode & 07777;
}

std::string outcome(const Result<bool>& result) {
    if (!result) return "error: " + result.error().message;
    return *result ? "true" : "false";
}

bool has_leftovers(const fs::path& directory) {
    for (const auto& entry : fs::directory_iterator(directory)) {
        if (entry.path().filename().string().find(".tmp-") != std::string::npos) return true;
    }
    return false;
}

class PrivateFile : public ::testing::Test {
protected:
    void SetUp() override { ASSERT_FALSE(dir_.path().empty()); }
    TempDir dir_;
};

TEST_F(PrivateFile, AMissingFileIsMissing) {
    const Result<PrivateRead> read = read_private_file(dir_.path() / "nothing");
    ASSERT_TRUE(read) << read.error().message;
    EXPECT_EQ(read->outcome, ReadOutcome::kMissing);
    EXPECT_TRUE(read->bytes.empty());
}

TEST_F(PrivateFile, WritesAndReadsBack) {
    const fs::path file = dir_.path() / "auth" / "deep" / "secret";
    ASSERT_TRUE(write_private_file(file, "hello"));
    const Result<PrivateRead> read = read_private_file(file);
    ASSERT_TRUE(read) << read.error().message;
    EXPECT_EQ(read->outcome, ReadOutcome::kFound);
    EXPECT_EQ(read->bytes, "hello");
    EXPECT_EQ(mode_of(file), 0600u);
    EXPECT_EQ(mode_of(file.parent_path()), 0700u);
    EXPECT_EQ(mode_of(file.parent_path().parent_path()), 0700u);
    EXPECT_FALSE(has_leftovers(file.parent_path()));
}

TEST_F(PrivateFile, ReplacesAtomicallyAndLeavesAnExistingParentAlone) {
    const fs::path file = dir_.path() / "shared" / "secret";
    fs::create_directories(file.parent_path());
    fs::permissions(file.parent_path(), fs::perms::owner_all | fs::perms::group_read | fs::perms::others_read);
    ASSERT_TRUE(write_private_file(file, "one"));
    ASSERT_TRUE(write_private_file(file, "two"));
    EXPECT_EQ(slurp(file), "two");
    EXPECT_EQ(mode_of(file.parent_path()), 0744u);
    EXPECT_FALSE(has_leftovers(file.parent_path()));
}

TEST_F(PrivateFile, ResolvesRelativeAndUnnormalPaths) {
    const fs::path file = dir_.path() / "a" / ".." / "b" / "secret";
    ASSERT_TRUE(write_private_file(file, "x"));
    EXPECT_EQ(slurp(dir_.path() / "b" / "secret"), "x");
}

TEST_F(PrivateFile, AnEmptyFileReadsAsMissing) {
    const fs::path file = dir_.path() / "empty";
    put(file, "", kPrivate);
    const Result<PrivateRead> read = read_private_file(file);
    ASSERT_TRUE(read);
    EXPECT_EQ(read->outcome, ReadOutcome::kMissing);
}

TEST_F(PrivateFile, RefusesAGroupReadableFile) {
    const fs::path file = dir_.path() / "open";
    put(file, "x", kPrivate | fs::perms::group_read);
    EXPECT_FALSE(read_private_file(file));
    put(file, "x", kPrivate | fs::perms::others_write);
    EXPECT_FALSE(read_private_file(file));
}

TEST_F(PrivateFile, RefusesSymlinks) {
    const fs::path real = dir_.path() / "real";
    put(real, "x", kPrivate);
    const fs::path link = dir_.path() / "link";
    fs::create_symlink(real, link);
    EXPECT_FALSE(read_private_file(link));
    EXPECT_FALSE(write_private_file(link, "y"));
    EXPECT_EQ(slurp(real), "x");
}

TEST_F(PrivateFile, FollowsASymlinkedParent) {
    fs::create_directories(dir_.path() / "real");
    fs::create_directory_symlink(dir_.path() / "real", dir_.path() / "linked");
    ASSERT_TRUE(write_private_file(dir_.path() / "linked" / "secret", "x"));
    EXPECT_EQ(slurp(dir_.path() / "real" / "secret"), "x");
    EXPECT_TRUE(remove_private_file_if(dir_.path() / "linked" / "secret", "x").value_or(false));
    EXPECT_FALSE(fs::exists(dir_.path() / "real" / "secret"));
}

TEST_F(PrivateFile, RefusesNonRegularTargets) {
    fs::create_directories(dir_.path() / "dir");
    EXPECT_FALSE(read_private_file(dir_.path() / "dir"));
    EXPECT_FALSE(write_private_file(dir_.path() / "dir", "x"));
    ASSERT_EQ(::mkfifo((dir_.path() / "fifo").c_str(), 0600), 0);
    EXPECT_FALSE(read_private_file(dir_.path() / "fifo"));
    EXPECT_FALSE(write_private_file(dir_.path() / "fifo", "x"));
}

TEST_F(PrivateFile, RefusesAHardLinkedTarget) {
    const fs::path file = dir_.path() / "secret";
    put(file, "x", kPrivate);
    fs::create_hard_link(file, dir_.path() / "other");
    EXPECT_FALSE(write_private_file(file, "y"));
    EXPECT_EQ(slurp(dir_.path() / "other"), "x");
}

TEST_F(PrivateFile, RefusesOversizedAndEmptyContents) {
    const fs::path file = dir_.path() / "big";
    EXPECT_FALSE(write_private_file(file, std::string(kPrivateFileLimit + 1, 'x')));
    EXPECT_FALSE(write_private_file(file, ""));
    EXPECT_FALSE(fs::exists(file));
    ASSERT_TRUE(write_private_file(file, std::string(kPrivateFileLimit, 'x')));
    const Result<PrivateRead> at_limit = read_private_file(file);
    ASSERT_TRUE(at_limit) << at_limit.error().message;
    EXPECT_EQ(at_limit->bytes.size(), kPrivateFileLimit);
    put(file, std::string(kPrivateFileLimit + 1, 'x'), kPrivate);
    EXPECT_FALSE(read_private_file(file));
}

TEST_F(PrivateFile, ABusyLockStopsTheWrite) {
    const fs::path file = dir_.path() / "secret";
    ASSERT_TRUE(write_private_file(file, "one"));
    const int lock = ::open((dir_.path() / ".secret.lock").c_str(), O_RDWR | O_CLOEXEC);
    ASSERT_GE(lock, 0);
    ASSERT_EQ(::flock(lock, LOCK_EX | LOCK_NB), 0);
    const Result<void> busy = write_private_file(file, "two");
    ASSERT_FALSE(busy);
    EXPECT_NE(busy.error().message.find("another writer"), std::string::npos) << busy.error().message;
    EXPECT_FALSE(remove_private_file_if(file, "one"));
    ::close(lock);
    EXPECT_EQ(slurp(file), "one");
    EXPECT_TRUE(write_private_file(file, "two"));
    EXPECT_FALSE(has_leftovers(dir_.path()));
}

TEST_F(PrivateFile, RemoveIfUnchanged) {
    EXPECT_EQ(outcome(remove_private_file_if(dir_.path() / "none" / "secret", "x")), "true");
    EXPECT_EQ(outcome(remove_private_file_if(dir_.path() / "secret", "x")), "true");
    const fs::path file = dir_.path() / "secret";
    ASSERT_TRUE(write_private_file(file, "same"));
    EXPECT_EQ(outcome(remove_private_file_if(file, "different")), "false");
    EXPECT_TRUE(fs::exists(file));
    EXPECT_EQ(outcome(remove_private_file_if(file, "same")), "true");
    EXPECT_FALSE(fs::exists(file));
}

TEST_F(PrivateFile, RemoveIfRefusesAnUnsafeFile) {
    const fs::path file = dir_.path() / "secret";
    put(file, "same", kPrivate | fs::perms::group_read);
    EXPECT_FALSE(remove_private_file_if(file, "same"));
    EXPECT_TRUE(fs::exists(file));
}

}
}
