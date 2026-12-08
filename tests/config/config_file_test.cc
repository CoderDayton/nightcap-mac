// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/config/config_file.h"

#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "nightcap/config/bootstrap.h"
#include "nightcap/config/load.h"
#include "support/environment.h"
#include "support/scratch.h"

namespace nightcap::config {
namespace {

namespace fs = std::filesystem;
using test_support::ReadFile;
using test_support::ScratchDir;
using test_support::WriteFile;

class ConfigFileTest : public testing::Test {
protected:
    fs::path File() const { return scratch_.path() / "config.yaml"; }
    fs::path Write(std::string_view text) const {
        WriteFile(File(), text);
        return File();
    }
    std::vector<std::string> Entries() const {
        std::vector<std::string> names;
        for (const auto& entry : fs::directory_iterator(scratch_.path())) names.push_back(entry.path().filename());
        std::ranges::sort(names);
        return names;
    }
    mode_t Mode() const {
        struct stat info{};
        ::stat(File().c_str(), &info);
        return info.st_mode & 0777;
    }

    ScratchDir scratch_;
};

TEST_F(ConfigFileTest, ReadsTheFile) {
    const ConfigText read = ReadConfigText(Write("graphics:\n  vsync: on\n"));
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.text, "graphics:\n  vsync: on\n");
}

TEST_F(ConfigFileTest, ReadRefusesAMissingFileASymlinkAndAnOversizedFileByFullPath) {
    ConfigText read = ReadConfigText(File());
    EXPECT_FALSE(read);
    EXPECT_TRUE(read.error.starts_with(File().string() + ": ")) << read.error;
    const fs::path target = scratch_.path() / "target.yaml";
    WriteFile(target, "a: 1\n");
    fs::create_symlink(target, File());
    read = ReadConfigText(File());
    EXPECT_NE(read.error.find("symlink"), std::string::npos) << read.error;
    EXPECT_TRUE(read.error.starts_with(File().string())) << read.error;
    fs::remove(File());
    Write(std::string(kMaximumConfigBytes + 1, '#'));
    read = ReadConfigText(File());
    EXPECT_EQ(read.error, File().string() + ": the file exceeds 1 MiB");
}

TEST_F(ConfigFileTest, SavesTextThatLoadsAndLeavesNoTemporary) {
    Write("graphics:\n  vsync: off\n");
    const SaveResult saved = SaveConfigText(File(), "graphics:\n  vsync: off\n", "graphics:\n  vsync: on\n");
    ASSERT_TRUE(saved) << saved.error;
    EXPECT_EQ(ReadFile(File()), "graphics:\n  vsync: on\n");
    EXPECT_EQ(Entries(), (std::vector<std::string>{".config.yaml.lock", "config.yaml"}));
}

TEST_F(ConfigFileTest, SavedFileIsPrivateToTheUser) {
    Write("a: 1\n");
    ::chmod(File().c_str(), 0644);
    ASSERT_TRUE(SaveConfigText(File(), "a: 1\n", "window:\n  width: 2\n"));
    EXPECT_EQ(Mode(), 0600u);
}

TEST_F(ConfigFileTest, AValueTheLoaderRejectsLeavesTheFileUntouched) {
    Write("graphics:\n  vsync: off\n");
    const SaveResult saved = SaveConfigText(File(), "graphics:\n  vsync: off\n", "graphics:\n  vsync: sometimes\n");
    EXPECT_FALSE(saved);
    EXPECT_NE(saved.error.find("graphics.vsync"), std::string::npos) << saved.error;
    EXPECT_EQ(ReadFile(File()), "graphics:\n  vsync: off\n");
}

TEST_F(ConfigFileTest, KeysANewerBuildOr0xWroteDoNotBlockSaving) {
    const std::string text = "graphics:\n  hdr: true\n  backend: vulkan\n  vsync: off\n";
    Write(text);
    EXPECT_TRUE(SaveConfigText(File(), text, "graphics:\n  hdr: true\n  backend: vulkan\n  vsync: on\n"));
}

TEST_F(ConfigFileTest, ASkippedValueChangedToAnotherBadOneOrANewUnknownKeyIsRefused) {
    const std::string text = "graphics:\n  vsync: maybe\n";
    Write(text);
    EXPECT_FALSE(SaveConfigText(File(), text, "graphics:\n  vsync: perhaps\n"));
    const SaveResult unknown = SaveConfigText(File(), text, "graphics:\n  vsync: maybe\n  hdr: 1\n");
    EXPECT_NE(unknown.error.find("unknown runtime configuration key: graphics.hdr"), std::string::npos);
    EXPECT_EQ(ReadFile(File()), text);
}

TEST_F(ConfigFileTest, BrokenYamlLeavesTheFileUntouchedAndNamesNoTemporary) {
    Write("a: 1\n");
    const SaveResult saved = SaveConfigText(File(), "a: 1\n", "graphics: [\n");
    EXPECT_FALSE(saved);
    EXPECT_EQ(saved.error.find(".tmp"), std::string::npos) << saved.error;
    EXPECT_EQ(ReadFile(File()), "a: 1\n");
}

TEST_F(ConfigFileTest, AnEnvironmentOverrideDoesNotHideABadValue) {
    Write("a: 1\n");
    ::setenv("NIGHTCAP_VSYNC", "on", 1);
    const SaveResult saved = SaveConfigText(File(), "a: 1\n", "graphics:\n  vsync: sometimes\n");
    ::unsetenv("NIGHTCAP_VSYNC");
    EXPECT_FALSE(saved);
}

TEST_F(ConfigFileTest, RefusesToOverwriteAFileThatChangedOnDisk) {
    Write("a: 2\n");
    const SaveResult saved = SaveConfigText(File(), "a: 1\n", "a: 3\n");
    EXPECT_FALSE(saved);
    EXPECT_TRUE(saved.changed_on_disk);
    EXPECT_EQ(saved.error, File().string() + ": the file changed on disk since it was read");
    EXPECT_EQ(ReadFile(File()), "a: 2\n");
}

TEST_F(ConfigFileTest, RefusesAMissingFileAndASymlink) {
    EXPECT_FALSE(SaveConfigText(File(), "", "a: 1\n"));
    EXPECT_FALSE(fs::exists(File()));
    const fs::path target = scratch_.path() / "target.yaml";
    WriteFile(target, "a: 1\n");
    fs::create_symlink(target, File());
    const SaveResult saved = SaveConfigText(File(), "a: 1\n", "a: 2\n");
    EXPECT_NE(saved.error.find("symlink"), std::string::npos) << saved.error;
    EXPECT_EQ(ReadFile(target), "a: 1\n");
    EXPECT_TRUE(fs::is_symlink(File()));
}

TEST_F(ConfigFileTest, ReportsADirectoryItCannotWriteTo) {
    if (::geteuid() == 0) GTEST_SKIP() << "root ignores directory modes";
    Write("a: 1\n");
    ASSERT_TRUE(SaveConfigText(File(), "a: 1\n", "a: 2\n"));
    ::chmod(scratch_.path().c_str(), 0500);
    const SaveResult saved = SaveConfigText(File(), "a: 2\n", "a: 3\n");
    ::chmod(scratch_.path().c_str(), 0700);
    EXPECT_FALSE(saved);
    EXPECT_TRUE(saved.error.starts_with(File().string() + ": ")) << saved.error;
    EXPECT_EQ(ReadFile(File()), "a: 2\n");
}

TEST_F(ConfigFileTest, AnEditedFirstRunFileSavesAndReadsBack) {
    const std::string first(DefaultConfigYaml());
    Write(first);
    const TextEdit edited = SetConfigString(first, "graphics.vsync", "on");
    ASSERT_TRUE(edited);
    ASSERT_TRUE(SaveConfigText(File(), first, edited.text));
    EXPECT_EQ(ReadConfigText(File()).text, edited.text);
}

TEST_F(ConfigFileTest, OptionalFilesReadMissingAsEmptyAndStopJustPastTheLimit) {
    const ConfigText missing = ReadOptionalTextFile(File());
    ASSERT_TRUE(missing);
    EXPECT_TRUE(missing.missing);
    EXPECT_EQ(missing.text, "");
    Write("12345");
    EXPECT_FALSE(ReadOptionalTextFile(File(), 4));
    EXPECT_TRUE(ReadOptionalTextFile(File(), 5));
}

TEST_F(ConfigFileTest, CheckedSavesCreateCheckTheBytesAndRefuseChanges) {
    std::string seen;
    SaveResult saved = SaveCheckedTextFile(File(), "", "{}\n", [&](std::string_view bytes) {
        seen = bytes;
        return std::string();
    });
    ASSERT_TRUE(saved) << saved.error;
    EXPECT_EQ(seen, "{}\n");
    EXPECT_EQ(Mode(), 0600u);
    saved = SaveCheckedTextFile(File(), "{}\n", "bad", [](std::string_view) { return std::string("no thanks"); });
    EXPECT_EQ(saved.error, "no thanks");
    EXPECT_EQ(ReadFile(File()), "{}\n");
    EXPECT_FALSE(SaveCheckedTextFile(File(), "", "x", nullptr));
    EXPECT_FALSE(SaveCheckedTextFile(File(), "{}", "x", nullptr));
}

TEST_F(ConfigFileTest, TheLoaderAcceptsAnEmptyOrCommentOnlyFile) {
    for (const std::string_view text : {"", "# only a comment\n", "\n\n"}) {
        const LoadResult loaded = Load(test_support::MapEnvironment(), Write(text));
        EXPECT_TRUE(loaded && loaded.ignored.empty()) << loaded.error;
        EXPECT_TRUE(loaded.file_loaded);
    }
}

}
}
