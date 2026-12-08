// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/text_file.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <gtest/gtest.h>

#include <random>
#include <string>

#include "runtime/atomic_write.h"
#include "support/scratch.h"

namespace nightcap::runtime {
namespace {

namespace fs = std::filesystem;
using nightcap::test_support::ReadFile;
using nightcap::test_support::ScratchDir;
using nightcap::test_support::WriteFile;

mode_t mode_of(const fs::path& path) {
    struct stat info{};
    EXPECT_EQ(::lstat(path.c_str(), &info), 0);
    return info.st_mode & 07777;
}

std::size_t entries_in(const fs::path& directory) {
    std::size_t count = 0;
    for ([[maybe_unused]] const auto& entry : fs::directory_iterator(directory)) ++count;
    return count;
}

TEST(TextFileTest, ErrnoMessageNamesTheAction) {
    EXPECT_EQ(ErrnoMessage("open", ENOENT), "open: No such file or directory");
}

TEST(TextFileTest, MissingFileIsOkOnlyWhenAllowed) {
    const ScratchDir dir;
    const TextRead allowed = ReadTextFile(dir.path() / "absent.txt", true);
    EXPECT_TRUE(allowed);
    EXPECT_TRUE(allowed.missing);
    const TextRead refused = ReadTextFile(dir.path() / "absent.txt", false);
    EXPECT_FALSE(refused);
    EXPECT_EQ(refused.error.rfind("absent.txt: cannot open the file: ", 0), 0u) << refused.error;
}

TEST(TextFileTest, RefusesSymlinksFifosAndDirectories) {
    const ScratchDir dir;
    WriteFile(dir.path() / "real.txt", "text");
    fs::create_symlink(dir.path() / "real.txt", dir.path() / "link.txt");
    EXPECT_EQ(ReadTextFile(dir.path() / "link.txt", false).error, "link.txt: refusing to read through a symlink");
    ASSERT_EQ(::mkfifo((dir.path() / "fifo").c_str(), 0600), 0);
    EXPECT_EQ(ReadTextFile(dir.path() / "fifo", false).error, "fifo: the file must be a regular file");
    EXPECT_NE(ReadTextFile(dir.path(), false).error.find("the file must be a regular file"), std::string::npos);
}

TEST(TextFileTest, BoundedReadNeverReturnsMoreThanLimitPlusOne) {
    const ScratchDir dir;
    std::mt19937 random(20261118);
    for (int round = 0; round < 200; ++round) {
        const std::size_t size = random() % 70000;
        const std::size_t limit = random() % 70000;
        WriteFile(dir.path() / "file", std::string(size, 'x'));
        const TextRead read = ReadTextFile(dir.path() / "file", false, limit);
        ASSERT_TRUE(read);
        ASSERT_LE(read.text.size(), limit + 1);
        ASSERT_EQ(read.text.size() > limit, size > limit) << size << " " << limit;
        if (size <= limit) {
            ASSERT_EQ(read.text.size(), size);
        }
    }
    EXPECT_EQ(ReadTextFile(dir.path() / "file", false, 0).text.size() <= 1, true);
}

TEST(TextFileTest, TailReturnsTheLastBytes) {
    const ScratchDir dir;
    WriteFile(dir.path() / "log", "0123456789");
    EXPECT_EQ(ReadTextTail(dir.path() / "log", 4).value(), "6789");
    EXPECT_EQ(ReadTextTail(dir.path() / "log", 100).value(), "0123456789");
    fs::create_symlink(dir.path() / "log", dir.path() / "link");
    EXPECT_FALSE(ReadTextTail(dir.path() / "link", 4));
    EXPECT_FALSE(ReadTextTail(dir.path() / "absent", 4));
}

TEST(TextFileTest, TemporaryIsPrivateAndBesideTheTarget) {
    const ScratchDir dir;
    const Result<fs::path> temporary = WritePrivateTemporary(dir.path() / "config.yaml", "a: 1\n");
    ASSERT_TRUE(temporary) << temporary.error().message;
    EXPECT_EQ(temporary->parent_path(), dir.path());
    EXPECT_EQ(temporary->filename().string().rfind(".config.yaml.tmp.", 0), 0u);
    EXPECT_EQ(mode_of(*temporary), 0600u);
    EXPECT_EQ(ReadFile(*temporary), "a: 1\n");
    const Result<fs::path> failed = WritePrivateTemporary(dir.path() / "missing/config.yaml", "x");
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().message.rfind("config.yaml: cannot create a temporary file: ", 0), 0u);
}

TEST(TextFileTest, AtomicWriteReplacesPrivately) {
    const ScratchDir dir;
    WriteFile(dir.path() / "state.json", "old");
    ASSERT_TRUE(AtomicWritePrivate(dir.path() / "state.json", "new"));
    EXPECT_EQ(ReadFile(dir.path() / "state.json"), "new");
    EXPECT_EQ(mode_of(dir.path() / "state.json"), 0600u);
    EXPECT_EQ(entries_in(dir.path()), 1u);
}

TEST(TextFileTest, AtomicWriteLeavesOldOrNewAtEveryCrashPoint) {
    std::mt19937 random(7);
    for (int round = 0; round < 50; ++round) {
        const std::string old_text(random() % 5000, 'o');
        const std::string new_text(1 + random() % 5000, 'n');
        for (const WriteStage crash :
             {WriteStage::kCreated, WriteStage::kHalfWritten, WriteStage::kWritten, WriteStage::kSynced,
              WriteStage::kRenamed}) {
            const ScratchDir dir;
            const fs::path target = dir.path() / "file";
            WriteFile(target, old_text);
            const Result<void> written =
                AtomicWritePrivateStoppingAt(target, new_text, [crash](WriteStage stage) { return stage == crash; });
            ASSERT_FALSE(written);
            const std::string seen = ReadFile(target);
            ASSERT_TRUE(seen == old_text || seen == new_text) << static_cast<int>(crash);
            ASSERT_EQ(seen == new_text, crash == WriteStage::kRenamed);
        }
    }
}

TEST(TextFileTest, CreatePrivateFileIsExclusive) {
    const ScratchDir dir;
    ASSERT_TRUE(CreatePrivateFile(dir.path() / "runtime.txt", "schema=3\n"));
    EXPECT_EQ(mode_of(dir.path() / "runtime.txt"), 0600u);
    EXPECT_FALSE(CreatePrivateFile(dir.path() / "runtime.txt", "again"));
    EXPECT_EQ(ReadFile(dir.path() / "runtime.txt"), "schema=3\n");
    fs::create_symlink(dir.path() / "elsewhere", dir.path() / "link");
    EXPECT_FALSE(CreatePrivateFile(dir.path() / "link", "x"));
    EXPECT_FALSE(fs::exists(dir.path() / "elsewhere"));
}

TEST(TextFileTest, PrivateDirectoryModes) {
    const ScratchDir dir;
    ASSERT_TRUE(EnsurePrivateDirectory(dir.path() / "a/b"));
    EXPECT_EQ(mode_of(dir.path() / "a/b"), 0700u);
    fs::create_directory(dir.path() / "shared");
    fs::permissions(dir.path() / "shared", fs::perms(0755));
    ASSERT_TRUE(EnsurePrivateDirectory(dir.path() / "shared", ExistingDirectory::kKeepMode));
    EXPECT_EQ(mode_of(dir.path() / "shared"), 0755u);
    ASSERT_TRUE(EnsurePrivateDirectory(dir.path() / "shared"));
    EXPECT_EQ(mode_of(dir.path() / "shared"), 0700u);
    ASSERT_TRUE(EnsurePrivateDirectory(dir.path() / "fresh", ExistingDirectory::kKeepMode));
    EXPECT_EQ(mode_of(dir.path() / "fresh"), 0700u);
    fs::create_directory_symlink(dir.path() / "shared", dir.path() / "link");
    EXPECT_FALSE(EnsurePrivateDirectory(dir.path() / "link"));
    WriteFile(dir.path() / "file", "x");
    EXPECT_FALSE(EnsurePrivateDirectory(dir.path() / "file"));
    EXPECT_FALSE(EnsurePrivateDirectory(""));
}

TEST(TextFileTest, WriteAllWritesEverything) {
    int ends[2];
    ASSERT_EQ(::pipe(ends), 0);
    EXPECT_TRUE(WriteAll(ends[1], "hello"));
    ::close(ends[1]);
    char buffer[8] = {};
    EXPECT_EQ(::read(ends[0], buffer, sizeof buffer), 5);
    ::close(ends[0]);
    EXPECT_FALSE(WriteAll(-1, "x"));
}

}
}
