// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/config/bootstrap.h"

#include <gtest/gtest.h>
#include <sys/stat.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "config/load/checks.h"
#include "support/scratch.h"

namespace nightcap::config {
namespace {

namespace fs = std::filesystem;
using test_support::ReadFile;
using test_support::WriteFile;
using testing::Clean;
using testing::MapEnvironment;
using testing::Says;
using testing::Why;

constexpr fs::perms kOwnerOnlyFile = fs::perms::owner_read | fs::perms::owner_write;

class ConfigBootstrapTest : public ::testing::Test {
protected:
    fs::path At(std::string_view relative) const { return scratch_.path() / relative; }

    fs::path Linked(std::string_view name, const fs::path& target) const {
        const fs::path link = At(name);
        fs::create_symlink(target, link);
        return link;
    }

    static fs::perms ModeOf(const fs::path& path) { return fs::symlink_status(path).permissions(); }

    test_support::ScratchDir scratch_;
};

TEST_F(ConfigBootstrapTest, CreatesAPrivateFirstRunFileThatLoadsCleanly) {
    const fs::path file = At("nested/nightcap/config.yaml");
    const mode_t umask_before = ::umask(0);
    const BootstrapResult made = EnsureConfigFile(file);
    ::umask(umask_before);

    ASSERT_TRUE(made) << made.error;
    EXPECT_TRUE(made.created);
    EXPECT_TRUE(fs::is_regular_file(fs::symlink_status(file)));
    EXPECT_EQ(ModeOf(file), kOwnerOnlyFile);
    EXPECT_EQ(ModeOf(file.parent_path()), fs::perms::owner_all);
    EXPECT_EQ(ReadFile(file), DefaultConfigYaml());

    const LoadResult loaded = Load(MapEnvironment(), file);
    ASSERT_TRUE(Clean(loaded)) << Why(loaded);
    EXPECT_TRUE(loaded.file_loaded);
    EXPECT_EQ(loaded.settings.appearance.theme, Theme::kRoblox);
    EXPECT_FALSE(loaded.settings.auth.keyring);
    EXPECT_EQ(loaded.settings.graphics.frame_rate_limit.mode, FrameRateLimit::Mode::kUnmanaged);
    EXPECT_EQ(loaded.settings.graphics.vsync, Vsync::kOff);
    EXPECT_EQ(loaded.settings.performance.memory_limit_mb, 0);
    EXPECT_EQ(loaded.settings.performance.gamemode, GameMode::kAuto);
    EXPECT_EQ(loaded.settings.audio.output_device, "default");
    EXPECT_EQ(loaded.settings.window.width, 1280);
}

TEST_F(ConfigBootstrapTest, TheFirstRunFileHasNoAndroidOnlyKeys) {
    const std::string_view defaults = DefaultConfigYaml();
    for (std::string_view retired :
         {"\ndevice:", " backend:", "texture_compression", "multithreaded_rendering", "physics_worker_mode",
          "roblox_library", "updates:", "Mocktail"}) {
        EXPECT_FALSE(defaults.contains(retired)) << retired;
    }
}

TEST_F(ConfigBootstrapTest, CopiesThe0xFileAndLeavesItAlone) {
    const fs::path old_file = At("mocktail/config.yaml");
    const fs::path new_file = At("nightcap/config.yaml");
    const std::string old_text = "device: pc-windows-11\ngraphics:\n  vsync: off\n";
    const std::string copied = "# " + old_text;
    WriteFile(old_file, old_text);

    const BootstrapResult first = EnsureConfigFile(new_file, old_file);
    ASSERT_TRUE(first) << first.error;
    EXPECT_TRUE(first.created);
    EXPECT_TRUE(first.imported);
    EXPECT_EQ(first.warning, "");
    EXPECT_EQ(ReadFile(new_file), copied);
    EXPECT_EQ(ReadFile(old_file), old_text);
    EXPECT_EQ(ModeOf(new_file), kOwnerOnlyFile);
    EXPECT_TRUE(Clean(Load(MapEnvironment(), new_file)));

    WriteFile(old_file, "graphics:\n  vsync: on\n");
    const BootstrapResult second = EnsureConfigFile(new_file, old_file);
    ASSERT_TRUE(second) << second.error;
    EXPECT_FALSE(second.created);
    EXPECT_EQ(ReadFile(new_file), copied);
}

TEST_F(ConfigBootstrapTest, WritesDefaultsWithoutA0xFileAndSkipsA0xSymlink) {
    const fs::path plain = At("nightcap/config.yaml");
    const BootstrapResult without = EnsureConfigFile(plain, At("missing.yaml"));
    ASSERT_TRUE(without) << without.error;
    EXPECT_FALSE(without.imported);
    EXPECT_EQ(ReadFile(plain), DefaultConfigYaml());

    const fs::path target = At("target.yaml");
    WriteFile(target, "version: 1\n");
    const fs::path link = Linked("link.yaml", target);
    const fs::path other = At("other/config.yaml");
    const BootstrapResult with_link = EnsureConfigFile(other, link);
    ASSERT_TRUE(with_link) << with_link.error;
    EXPECT_TRUE(with_link.created);
    EXPECT_FALSE(with_link.imported);
    EXPECT_TRUE(Says(with_link.warning, link.string()));
    EXPECT_TRUE(Says(with_link.warning, "symlink"));
    EXPECT_EQ(ReadFile(other), DefaultConfigYaml());
    EXPECT_EQ(ReadFile(target), "version: 1\n");
}

TEST_F(ConfigBootstrapTest, SkipsAnInvalidOrOversized0xFileWithAWarning) {
    const fs::path old_file = At("old.yaml");
    const std::vector<std::string> unusable{"graphics: [\n", "version: 2\n", std::string(1024 * 1024 + 1, '#')};
    for (const std::string& text : unusable) {
        WriteFile(old_file, text);
        const fs::path new_file = At(std::to_string(text.size())) / "config.yaml";
        const BootstrapResult made = EnsureConfigFile(new_file, old_file);
        ASSERT_TRUE(made) << made.error;
        EXPECT_FALSE(made.imported);
        EXPECT_TRUE(Says(made.warning, old_file.string()));
        EXPECT_EQ(ReadFile(new_file), DefaultConfigYaml());
        EXPECT_EQ(ReadFile(old_file), text);
    }
}

TEST_F(ConfigBootstrapTest, PreservesAnExistingRegularFile) {
    const fs::path file = At("config.yaml");
    WriteFile(file, "user: settings\n");
    const BootstrapResult kept = EnsureConfigFile(file);
    ASSERT_TRUE(kept) << kept.error;
    EXPECT_FALSE(kept.created);
    EXPECT_EQ(ReadFile(file), "user: settings\n");
}

TEST_F(ConfigBootstrapTest, RejectsASymlinkAndANonRegularEntry) {
    const fs::path target = At("owned.yaml");
    WriteFile(target, "owned: true\n");
    const BootstrapResult through_link = EnsureConfigFile(Linked("linked.yaml", target));
    EXPECT_FALSE(through_link);
    EXPECT_TRUE(Says(through_link.error, "symlink"));
    EXPECT_EQ(ReadFile(target), "owned: true\n");

    const fs::path folder = At("directory.yaml");
    ASSERT_TRUE(fs::create_directory(folder));
    const BootstrapResult onto_folder = EnsureConfigFile(folder);
    EXPECT_FALSE(onto_folder);
    EXPECT_TRUE(Says(onto_folder.error, "regular file"));
}

TEST_F(ConfigBootstrapTest, PublishesOnlyOneWinnerDuringAFirstRunRace) {
    const fs::path file = At("race/config.yaml");
    std::vector<BootstrapResult> results(12);
    {
        std::vector<std::jthread> racers;
        for (BootstrapResult& result : results) {
            racers.emplace_back([&file, &result] { result = EnsureConfigFile(file); });
        }
    }
    for (const BootstrapResult& result : results) ASSERT_TRUE(result) << result.error;
    EXPECT_EQ(std::ranges::count(results, true, &BootstrapResult::created), 1);
    EXPECT_EQ(ReadFile(file), DefaultConfigYaml());
}

}
}
