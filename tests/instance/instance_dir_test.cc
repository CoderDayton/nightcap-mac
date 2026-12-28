// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/instance/instance_dir.h"

#include <gtest/gtest.h>
#include <sys/stat.h>

#include <filesystem>
#include <string>

#include "nightcap/instance/install.h"
#include "fixtures.h"

namespace nightcap::instance {
namespace {

namespace fs = std::filesystem;
using testing::mode_of;
using testing::ScopedVariable;
using testing::TempDir;

TEST(InstanceDirTest, CreatesPrivateLevelsUnderTheRuntimeDir) {
    TempDir runtime;
    ASSERT_EQ(mode_of(runtime.path()), 0700u);
    const ScopedVariable variable("XDG_RUNTIME_DIR", runtime.path().string());
    const auto dir = InstanceDir::for_this_install();
    ASSERT_TRUE(dir) << dir.error().message;
    EXPECT_EQ(dir->path(), runtime.path() / "nightcap" / install_key());
    EXPECT_EQ(mode_of(runtime.path() / "nightcap"), 0700u);
    EXPECT_EQ(mode_of(dir->path()), 0700u);
    EXPECT_EQ(dir->lock_path(), dir->path() / "instance.lock");
    EXPECT_EQ(dir->channel_path(), dir->path() / "channel.sock");
    const auto again = InstanceDir::for_this_install();
    ASSERT_TRUE(again) << again.error().message;
    EXPECT_EQ(again->path(), dir->path());
}

TEST(InstanceDirTest, SharedBaseIsTheAppFolderOnlyInsideFlatpak) {
    const fs::path runtime = "/run/user/1000";
    EXPECT_EQ(shared_base(runtime, ""), runtime);
    EXPECT_EQ(shared_base(runtime, "io.example.App"), runtime / "app" / "io.example.App");
    EXPECT_EQ(shared_base(runtime, ".."), runtime);
    EXPECT_EQ(shared_base(runtime, "."), runtime);
    EXPECT_EQ(shared_base(runtime, "a/b"), runtime);
}

TEST(InstanceDirTest, UsesTheSharedAppFolderInsideFlatpak) {
    TempDir runtime;
    const fs::path shared = runtime.path() / "app" / "a.b";
    fs::create_directories(shared);
    const ScopedVariable variable("XDG_RUNTIME_DIR", runtime.path().string());
    const ScopedVariable sandbox("FLATPAK_ID", "a.b");
    const auto dir = InstanceDir::for_this_install();
    ASSERT_TRUE(dir) << dir.error().message;
    EXPECT_EQ(dir->path(), shared / "nightcap" / install_key());
    EXPECT_EQ(mode_of(dir->path()), 0700u);
}

TEST(InstanceDirTest, FailsInsideFlatpakWithoutTheSharedAppFolder) {
    TempDir runtime;
    const ScopedVariable variable("XDG_RUNTIME_DIR", runtime.path().string());
    const ScopedVariable sandbox("FLATPAK_ID", "a.b");
    EXPECT_FALSE(InstanceDir::for_this_install());
    EXPECT_FALSE(fs::exists(runtime.path() / "nightcap"));
}

TEST(InstanceDirTest, RefusesAGroupWritableLevel) {
    TempDir runtime;
    const ScopedVariable variable("XDG_RUNTIME_DIR", runtime.path().string());
    ASSERT_EQ(::mkdir((runtime.path() / "nightcap").c_str(), 0700), 0);
    ASSERT_EQ(::chmod((runtime.path() / "nightcap").c_str(), 0770), 0);
    EXPECT_FALSE(InstanceDir::for_this_install());
    EXPECT_EQ(mode_of(runtime.path() / "nightcap"), 0770u);
}

TEST(InstanceDirTest, RefusesASymlinkedLevel) {
    TempDir runtime;
    TempDir elsewhere;
    const ScopedVariable variable("XDG_RUNTIME_DIR", runtime.path().string());
    fs::create_directory_symlink(elsewhere.path(), runtime.path() / "nightcap");
    EXPECT_FALSE(InstanceDir::for_this_install());
}

TEST(InstanceDirTest, AtCreatesAPrivateFolder) {
    TempDir state;
    const auto dir = InstanceDir::at(state.path() / "canary");
    ASSERT_TRUE(dir) << dir.error().message;
    EXPECT_EQ(dir->path(), state.path() / "canary");
    EXPECT_EQ(mode_of(dir->path()), 0700u);
}

TEST(InstanceDirTest, AtRefusesARelativePathAndAMissingParent) {
    TempDir state;
    EXPECT_FALSE(InstanceDir::at("relative/canary"));
    EXPECT_FALSE(InstanceDir::at(state.path() / "missing" / "canary"));
}

// As in the Flatpak, whose state folder is deep inside the home folder.
TEST(InstanceDirTest, AFolderTooLongForSocketsKeepsThemInTheRuntimeDir) {
    TempDir state;
    TempDir runtime;
    const ScopedVariable variable("XDG_RUNTIME_DIR", runtime.path().string());
    const fs::path long_folder = state.path() / std::string(120, 'a');
    const auto dir = InstanceDir::at(long_folder);
    ASSERT_TRUE(dir) << dir.error().message;
    EXPECT_EQ(dir->lock_path(), long_folder / "instance.lock");
    EXPECT_EQ(dir->sockets(), runtime.path() / "nightcap" / path_key(long_folder));
    EXPECT_EQ(dir->channel_path(), dir->sockets() / "channel.sock");
    EXPECT_EQ(mode_of(dir->sockets()), 0700u);

    const ScopedVariable inherited(kInstanceDirVariable, long_folder.string());
    const auto child = InstanceDir::from_environment();
    ASSERT_TRUE(child);
    EXPECT_EQ(child->lock_path(), dir->lock_path());
    EXPECT_EQ(child->channel_path(), dir->channel_path());
}

TEST(InstanceDirTest, FromEnvironmentChecksWithoutCreating) {
    TempDir state;
    {
        const ScopedVariable variable(kInstanceDirVariable, std::nullopt);
        EXPECT_FALSE(InstanceDir::from_environment());
    }
    {
        const ScopedVariable variable(kInstanceDirVariable, "relative");
        EXPECT_FALSE(InstanceDir::from_environment());
    }
    {
        const ScopedVariable variable(kInstanceDirVariable, (state.path() / "missing").string());
        EXPECT_FALSE(InstanceDir::from_environment());
        EXPECT_FALSE(fs::exists(state.path() / "missing"));
    }
    {
        ASSERT_EQ(::mkdir((state.path() / "open").c_str(), 0700), 0);
        ASSERT_EQ(::chmod((state.path() / "open").c_str(), 0755), 0);
        const ScopedVariable variable(kInstanceDirVariable, (state.path() / "open").string());
        EXPECT_FALSE(InstanceDir::from_environment());
    }
    {
        const ScopedVariable variable(kInstanceDirVariable, state.path().string());
        const auto dir = InstanceDir::from_environment();
        ASSERT_TRUE(dir);
        EXPECT_EQ(dir->path(), state.path());
    }
}

}
}
