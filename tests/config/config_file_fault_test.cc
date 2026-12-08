// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "config/file_ops.h"
#include "nightcap/config/config_file.h"
#include "support/scratch.h"

namespace nightcap::config {
namespace {

namespace fs = std::filesystem;
using test_support::ReadFile;
using test_support::ScratchDir;
using test_support::WriteFile;

class OpsGuard {
public:
    OpsGuard() : saved_(CurrentFileOps()) {}
    ~OpsGuard() { CurrentFileOps() = saved_; }
    OpsGuard(const OpsGuard&) = delete;
    OpsGuard& operator=(const OpsGuard&) = delete;

private:
    FileOps saved_;
};

ssize_t NoSpace(int, const void*, std::size_t) {
    errno = ENOSPC;
    return -1;
}

int CrossDevice(const char*, const char*) {
    errno = EXDEV;
    return -1;
}

int Unsupported(const char*, const char*) {
    errno = EINVAL;
    return -1;
}

int SlowSync(int fd) {
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    return ::fsync(fd);
}

std::size_t Temporaries(const fs::path& directory) {
    std::size_t count = 0;
    for (const auto& entry : fs::directory_iterator(directory)) {
        if (entry.path().filename().string().find(".tmp.") != std::string::npos) ++count;
    }
    return count;
}

TEST(ConfigFileFaultTest, AFullDiskLeavesTheFileAndNoTemporary) {
    ScratchDir scratch;
    const fs::path file = scratch.path() / "config.yaml";
    WriteFile(file, "a: 1\n");
    const OpsGuard guard;
    CurrentFileOps().write = &NoSpace;
    const SaveResult saved = SaveConfigText(file, "a: 1\n", "a: 2\n");
    EXPECT_FALSE(saved);
    EXPECT_TRUE(saved.error.starts_with(file.string() + ": ")) << saved.error;
    EXPECT_NE(saved.error.find("No space left on device"), std::string::npos) << saved.error;
    EXPECT_EQ(saved.error.find(".tmp"), std::string::npos) << saved.error;
    EXPECT_EQ(ReadFile(file), "a: 1\n");
    EXPECT_EQ(Temporaries(scratch.path()), 0u);
}

TEST(ConfigFileFaultTest, AFailedRenameLeavesTheFileAndNoTemporary) {
    ScratchDir scratch;
    const fs::path file = scratch.path() / "config.yaml";
    WriteFile(file, "a: 1\n");
    const OpsGuard guard;
    CurrentFileOps().rename = &CrossDevice;
    const SaveResult saved = SaveConfigText(file, "a: 1\n", "a: 2\n");
    EXPECT_EQ(saved.error, file.string() + ": cannot replace the file: Invalid cross-device link");
    EXPECT_EQ(ReadFile(file), "a: 1\n");
    EXPECT_EQ(Temporaries(scratch.path()), 0u);
}

TEST(ConfigFileFaultTest, CreateOnceNeverReplacesAndFallsBackWithoutRenameNoReplace) {
    ScratchDir scratch;
    const fs::path file = scratch.path() / "config.yaml";
    Result<bool> created = CreateFileOnce(file, "first\n");
    ASSERT_TRUE(created) << created.error().message;
    EXPECT_TRUE(*created);
    created = CreateFileOnce(file, "second\n");
    ASSERT_TRUE(created);
    EXPECT_FALSE(*created);
    EXPECT_EQ(ReadFile(file), "first\n");

    const OpsGuard guard;
    CurrentFileOps().rename_noreplace = &Unsupported;
    const fs::path other = scratch.path() / "other.yaml";
    created = CreateFileOnce(other, "made\n");
    ASSERT_TRUE(created) << created.error().message;
    EXPECT_TRUE(*created);
    EXPECT_EQ(ReadFile(other), "made\n");
    created = CreateFileOnce(other, "again\n");
    ASSERT_TRUE(created);
    EXPECT_FALSE(*created);
    EXPECT_EQ(ReadFile(other), "made\n");
    EXPECT_EQ(Temporaries(scratch.path()), 0u);

    const fs::path link = scratch.path() / "link.yaml";
    fs::create_symlink(file, link);
    created = CreateFileOnce(link, "x\n");
    ASSERT_TRUE(created);
    EXPECT_FALSE(*created);
    EXPECT_EQ(ReadFile(file), "first\n");
}

TEST(ConfigFileFaultTest, TwoProcessesSavingAtOnceNeverBothWin) {
    ScratchDir scratch;
    const fs::path file = scratch.path() / "config.yaml";
    WriteFile(file, "a: 1\n");
    int gate[2];
    ASSERT_EQ(::pipe(gate), 0);
    std::vector<pid_t> children;
    for (const char* text : {"a: 2\n", "a: 3\n"}) {
        const pid_t child = ::fork();
        ASSERT_GE(child, 0);
        if (child == 0) {
            ::close(gate[1]);
            char byte = 0;
            (void)::read(gate[0], &byte, 1);
            CurrentFileOps().fsync = &SlowSync;
            const SaveResult saved = SaveConfigText(file, "a: 1\n", text);
            ::_exit(saved ? 0 : (saved.changed_on_disk ? 1 : 2));
        }
        children.push_back(child);
    }
    ::close(gate[0]);
    ::close(gate[1]);
    std::vector<int> codes;
    for (const pid_t child : children) {
        int status = 0;
        ASSERT_EQ(::waitpid(child, &status, 0), child);
        ASSERT_TRUE(WIFEXITED(status));
        codes.push_back(WEXITSTATUS(status));
    }
    std::ranges::sort(codes);
    EXPECT_EQ(codes, (std::vector<int>{0, 1}));
    const std::string final_text = ReadFile(file);
    EXPECT_TRUE(final_text == "a: 2\n" || final_text == "a: 3\n") << final_text;
}

TEST(ConfigFileFaultTest, SavedEditsRebaseOnAnUnrelatedChangeAndReportARealConflict) {
    ScratchDir scratch;
    const fs::path file = scratch.path() / "config.yaml";
    const std::string original = "graphics:\n  vsync: off\nwindow:\n  width: 1280\n";
    WriteFile(file, "graphics:\n  vsync: off\nwindow:\n  width: 800\n");
    const std::vector<Edit> edits = {{"graphics.vsync", "on"}};
    TextEdit saved = SaveConfigEdits(file, original, edits);
    ASSERT_TRUE(saved) << saved.error;
    EXPECT_EQ(saved.text, "graphics:\n  vsync: on\nwindow:\n  width: 800\n");
    EXPECT_EQ(ReadFile(file), saved.text);

    WriteFile(file, "graphics:\n  vsync: off\nwindow:\n  width: 800\n");
    const std::vector<Edit> back = {{"graphics.vsync", "off"}};
    saved = SaveConfigEdits(file, "graphics:\n  vsync: on\nwindow:\n  width: 800\n", back);
    EXPECT_FALSE(saved);
    EXPECT_EQ(saved.error, file.string() + ": graphics.vsync changed on disk since it was read");
}

TEST(ConfigFileFaultTest, SavedEditsStripRetiredKeysAndApplyAllOrNothing) {
    ScratchDir scratch;
    const fs::path file = scratch.path() / "config.yaml";
    const std::string original = "graphics:\n  backend: vulkan\n  vsync: off\nnetwork:\n  use_system_proxy: false\n";
    WriteFile(file, original);
    const std::vector<Edit> proxy = {{"network.proxy_host", "127.0.0.1"}, {"network.proxy_port", "8080"}};
    const TextEdit saved = SaveConfigEdits(file, original, proxy);
    ASSERT_TRUE(saved) << saved.error;
    EXPECT_EQ(saved.text,
              "graphics:\n  # backend: vulkan\n  vsync: off\nnetwork:\n  use_system_proxy: false\n"
              "  proxy_host: 127.0.0.1\n  proxy_port: 8080\n");
    const std::vector<Edit> half = {{"network.proxy_port", "70000"}};
    EXPECT_FALSE(SaveConfigEdits(file, saved.text, half));
    EXPECT_EQ(ReadFile(file), saved.text);
}

}
}
