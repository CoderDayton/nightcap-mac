// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/config/store.h"

#include <gtest/gtest.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>

#include "nightcap/config/bootstrap.h"
#include "nightcap/config/editor.h"

namespace nightcap::config {
namespace {

class ConfigStoreTest : public testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/nightcap_config_store_XXXXXX";
    const char* created = mkdtemp(pattern);
    ASSERT_NE(created, nullptr);
    directory_ = created;
    file_ = directory_ / "config.yaml";
  }

  void TearDown() override {
    std::error_code error;
    std::filesystem::remove_all(directory_, error);
  }

  void Write(const std::filesystem::path& path, std::string_view contents) {
    std::ofstream(path, std::ios::binary) << contents;
  }

  std::string Read(const std::filesystem::path& path) {
    std::ostringstream contents;
    contents << std::ifstream(path, std::ios::binary).rdbuf();
    return contents.str();
  }

  mode_t Mode(const std::filesystem::path& path) {
    struct stat metadata = {};
    return stat(path.c_str(), &metadata) == 0 ? metadata.st_mode & 0777 : 0;
  }

  std::size_t EntryCount() {
    std::size_t count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(directory_)) {
      (void)entry;
      ++count;
    }
    return count;
  }

  std::filesystem::path directory_;
  std::filesystem::path file_;
};

constexpr std::string_view kBefore = "graphics:\n  vsync: auto\n";
constexpr std::string_view kAfter = "graphics:\n  vsync: off\n";

TEST_F(ConfigStoreTest, ReadsTheFile) {
  Write(file_, kBefore);
  const ConfigText read = ReadConfigText(file_);
  ASSERT_TRUE(read) << read.error;
  EXPECT_EQ(read.text, kBefore);
}

TEST_F(ConfigStoreTest, ReadRefusesAMissingFileAndASymlink) {
  EXPECT_FALSE(ReadConfigText(file_));

  const std::filesystem::path target = directory_ / "target.yaml";
  Write(target, kBefore);
  std::filesystem::create_symlink(target, file_);
  EXPECT_FALSE(ReadConfigText(file_));
}

TEST_F(ConfigStoreTest, SavesTextThatLoads) {
  Write(file_, kBefore);
  const SaveResult saved = SaveConfigText(file_, kBefore, kAfter);
  ASSERT_TRUE(saved) << saved.error;
  EXPECT_EQ(Read(file_), kAfter);
  EXPECT_EQ(EntryCount(), 1u);
}

TEST_F(ConfigStoreTest, SavedFileIsPrivateToTheUser) {
  Write(file_, kBefore);
  ASSERT_EQ(chmod(file_.c_str(), 0644), 0);
  ASSERT_TRUE(SaveConfigText(file_, kBefore, kAfter));
  EXPECT_EQ(Mode(file_), 0600u);
}

TEST_F(ConfigStoreTest, AValueTheLoaderRejectsLeavesTheFileUntouched) {
  Write(file_, kBefore);
  const SaveResult saved = SaveConfigText(file_, kBefore, "graphics:\n  vsync: sideways\n");
  EXPECT_FALSE(saved);
  EXPECT_NE(saved.error.find("graphics.vsync"), std::string::npos) << saved.error;
  EXPECT_EQ(Read(file_), kBefore);
  EXPECT_EQ(EntryCount(), 1u);
}

// A key a nightly build wrote must not block saving other settings, but a
// bad value in the edit itself is still refused.
TEST_F(ConfigStoreTest, AKeyFromANewerBuildDoesNotBlockSaving) {
  const std::string before = "graphics:\n  vsync: auto\n  future_upscaler: fsr4\n";
  const std::string after = "graphics:\n  vsync: off\n  future_upscaler: fsr4\n";
  Write(file_, before);
  const SaveResult saved = SaveConfigText(file_, before, after);
  ASSERT_TRUE(saved) << saved.error;
  EXPECT_EQ(Read(file_), after);

  const SaveResult refused = SaveConfigText(file_, after, "graphics:\n  vsync: sideways\n  future_upscaler: fsr4\n");
  EXPECT_FALSE(refused);
  EXPECT_NE(refused.error.find("graphics.vsync"), std::string::npos) << refused.error;
  EXPECT_EQ(Read(file_), after);
}

// A 0.x file keeps its Android-only keys through a save.
TEST_F(ConfigStoreTest, KeysOnlyNightcap0xReadDoNotBlockSaving) {
  const std::string before = "device: pc-windows-11\ngraphics:\n  backend: direct-vulkan\n  vsync: auto\n";
  const std::string after = "device: pc-windows-11\ngraphics:\n  backend: direct-vulkan\n  vsync: off\n";
  Write(file_, before);
  const SaveResult saved = SaveConfigText(file_, before, after);
  ASSERT_TRUE(saved) << saved.error;
  EXPECT_EQ(Read(file_), after);
}

TEST_F(ConfigStoreTest, ChangingASkippedValueToAnotherBadOneIsRefused) {
  const std::string before = "graphics:\n  vsync: future-mode\n";
  Write(file_, before);
  const SaveResult kept = SaveConfigText(file_, before, "graphics:\n  vsync: future-mode\n  present_mode: fifo\n");
  ASSERT_TRUE(kept) << kept.error;

  const std::string current = Read(file_);
  const SaveResult refused =
      SaveConfigText(file_, current, "graphics:\n  vsync: futrue-mode\n  present_mode: fifo\n");
  EXPECT_FALSE(refused);
  EXPECT_NE(refused.error.find("graphics.vsync"), std::string::npos) << refused.error;
  EXPECT_EQ(Read(file_), current);
}

TEST_F(ConfigStoreTest, BrokenYamlLeavesTheFileUntouched) {
  Write(file_, kBefore);
  EXPECT_FALSE(SaveConfigText(file_, kBefore, "graphics: [1, 2\n"));
  EXPECT_EQ(Read(file_), kBefore);
  EXPECT_EQ(EntryCount(), 1u);
}

TEST_F(ConfigStoreTest, AnEnvironmentOverrideDoesNotHideABadValue) {
  Write(file_, kBefore);
  ASSERT_EQ(setenv("NIGHTCAP_VSYNC", "off", 1), 0);
  const SaveResult saved = SaveConfigText(file_, kBefore, "graphics:\n  vsync: sideways\n");
  ASSERT_EQ(unsetenv("NIGHTCAP_VSYNC"), 0);
  EXPECT_FALSE(saved);
  EXPECT_EQ(Read(file_), kBefore);
}

TEST_F(ConfigStoreTest, RefusesToOverwriteAFileThatChangedOnDisk) {
  const std::string by_hand = "graphics:\n  vsync: on\n  present_mode: fifo\n";
  Write(file_, by_hand);
  const SaveResult saved = SaveConfigText(file_, kBefore, kAfter);
  EXPECT_FALSE(saved);
  EXPECT_NE(saved.error.find("changed"), std::string::npos) << saved.error;
  EXPECT_EQ(Read(file_), by_hand);
  EXPECT_EQ(EntryCount(), 1u);
}

TEST_F(ConfigStoreTest, RefusesAMissingFile) {
  EXPECT_FALSE(SaveConfigText(file_, "", kAfter));
  EXPECT_FALSE(std::filesystem::exists(file_));
  EXPECT_EQ(EntryCount(), 0u);
}

TEST_F(ConfigStoreTest, RefusesASymlinkAndLeavesItsTargetAlone) {
  const std::filesystem::path target = directory_ / "target.yaml";
  Write(target, kBefore);
  std::filesystem::create_symlink(target, file_);

  EXPECT_FALSE(SaveConfigText(file_, kBefore, kAfter));
  EXPECT_TRUE(std::filesystem::is_symlink(file_));
  EXPECT_EQ(Read(target), kBefore);
  EXPECT_EQ(EntryCount(), 2u);
}

TEST_F(ConfigStoreTest, ReportsADirectoryItCannotWriteTo) {
  if (geteuid() == 0) {
    GTEST_SKIP() << "root can write to any directory";
  }
  Write(file_, kBefore);
  ASSERT_EQ(chmod(directory_.c_str(), 0500), 0);
  const SaveResult saved = SaveConfigText(file_, kBefore, kAfter);
  ASSERT_EQ(chmod(directory_.c_str(), 0700), 0);
  EXPECT_FALSE(saved);
  EXPECT_EQ(Read(file_), kBefore);
}

TEST_F(ConfigStoreTest, AnEditedFirstRunFileSavesAndReadsBack) {
  ASSERT_TRUE(EnsureConfigFile(file_));
  const ConfigText read = ReadConfigText(file_);
  ASSERT_TRUE(read) << read.error;

  const TextEdit edit = SetConfigString(read.text, "graphics.vsync", "on");
  ASSERT_TRUE(edit) << edit.error;
  const SaveResult saved = SaveConfigText(file_, read.text, edit.text);
  ASSERT_TRUE(saved) << saved.error;
  EXPECT_EQ(ReadConfigText(file_).text, edit.text);
  EXPECT_EQ(Mode(file_), 0600u);
}

std::string AcceptAnything(const std::filesystem::path&) { return {}; }

TEST_F(ConfigStoreTest, AnOptionalFileThatIsMissingReadsAsEmpty) {
  const std::filesystem::path extra = directory_ / "extra.json";
  const ConfigText read = ReadOptionalTextFile(extra);
  ASSERT_TRUE(read) << read.error;
  EXPECT_EQ(read.text, "");

  Write(extra, "{}\n");
  EXPECT_EQ(ReadOptionalTextFile(extra).text, "{}\n");
}

TEST_F(ConfigStoreTest, AnOptionalFileIsReadOnlyJustPastItsLimit) {
  const std::filesystem::path extra = directory_ / "extra.json";
  Write(extra, std::string(10000, 'x'));
  EXPECT_EQ(ReadOptionalTextFile(extra, 10000).text.size(), 10000u);
  EXPECT_EQ(ReadOptionalTextFile(extra, 9999).text.size(), 10000u);
  // One byte past the limit is enough to tell the file is larger.
  const ConfigText read = ReadOptionalTextFile(extra, 4);
  ASSERT_TRUE(read) << read.error;
  EXPECT_EQ(read.text, "xxxxx");
}

TEST_F(ConfigStoreTest, ACheckedSaveCreatesAMissingFile) {
  const std::filesystem::path extra = directory_ / "extra.json";
  std::string checked;
  const SaveResult saved = SaveCheckedTextFile(extra, "", "{\"a\": 1}\n", [&](const std::filesystem::path& candidate) {
    checked = Read(candidate);
    return std::string();
  });
  ASSERT_TRUE(saved) << saved.error;
  // The check saw the bytes that were then published.
  EXPECT_EQ(checked, "{\"a\": 1}\n");
  EXPECT_EQ(Read(extra), "{\"a\": 1}\n");
  EXPECT_EQ(Mode(extra), 0600u);
  EXPECT_EQ(EntryCount(), 1u);
}

TEST_F(ConfigStoreTest, ACheckedSaveThatFailsItsCheckChangesNothing) {
  const std::filesystem::path extra = directory_ / "extra.json";
  Write(extra, "{}\n");
  const SaveResult saved = SaveCheckedTextFile(extra, "{}\n", "nonsense",
                                               [](const std::filesystem::path&) { return std::string("no good"); });
  EXPECT_FALSE(saved);
  EXPECT_EQ(saved.error, "no good");
  EXPECT_EQ(Read(extra), "{}\n");
  EXPECT_EQ(EntryCount(), 1u);
}

TEST_F(ConfigStoreTest, ACheckedSaveRefusesAFileThatAppearedOrChanged) {
  const std::filesystem::path extra = directory_ / "extra.json";
  Write(extra, "{\"by_hand\": 1}\n");
  EXPECT_FALSE(SaveCheckedTextFile(extra, "", "{}\n", AcceptAnything));
  EXPECT_FALSE(SaveCheckedTextFile(extra, "{}\n", "{}\n", AcceptAnything));
  EXPECT_EQ(Read(extra), "{\"by_hand\": 1}\n");
}

TEST_F(ConfigStoreTest, ACheckedSaveRefusesASymlink) {
  const std::filesystem::path target = directory_ / "target.json";
  const std::filesystem::path extra = directory_ / "extra.json";
  Write(target, "{}\n");
  std::filesystem::create_symlink(target, extra);
  EXPECT_FALSE(SaveCheckedTextFile(extra, "{}\n", "{\"a\": 1}\n", AcceptAnything));
  EXPECT_FALSE(ReadOptionalTextFile(extra));
  EXPECT_EQ(Read(target), "{}\n");
}

}  // namespace
}  // namespace nightcap::config
