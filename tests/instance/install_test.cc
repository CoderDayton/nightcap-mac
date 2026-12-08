// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/instance/install.h"

#include <gtest/gtest.h>

#include <filesystem>

#include "fixtures.h"

namespace nightcap::instance {
namespace {

namespace fs = std::filesystem;
using testing::ScopedVariable;
using testing::TempDir;

fs::path this_executable() { return fs::canonical(fs::read_symlink("/proc/self/exe")); }

TEST(InstallTest, KeyIsSixteenLowercaseHexDigitsAndStable) {
    const std::string key = install_key();
    ASSERT_EQ(key.size(), 16u);
    for (const char digit : key) EXPECT_TRUE((digit >= '0' && digit <= '9') || (digit >= 'a' && digit <= 'f')) << key;
    EXPECT_EQ(install_key(), key);
}

TEST(InstallTest, IdentityIsTheExecutableOutsideAnAppImage) {
    const ScopedVariable appimage("APPIMAGE", std::nullopt);
    const ScopedVariable appdir("APPDIR", std::nullopt);
    EXPECT_EQ(install_identity(), this_executable());
}

TEST(InstallTest, IdentityIsTheAppImageWhenTheExecutableIsInsideAppDir) {
    TempDir temp;
    const fs::path image = temp.path() / "Nightcap.AppImage";
    testing::put(image, "image");
    const ScopedVariable appimage("APPIMAGE", image.string());
    const ScopedVariable appdir("APPDIR", this_executable().parent_path().string());
    EXPECT_EQ(install_identity(), fs::canonical(image));
}

TEST(InstallTest, AnUnresolvableAppImageIsLexicallyNormal) {
    TempDir temp;
    const ScopedVariable appimage("APPIMAGE", (temp.path() / "missing/../Nightcap.AppImage").string());
    const ScopedVariable appdir("APPDIR", this_executable().parent_path().string());
    EXPECT_EQ(install_identity(), (temp.path() / "Nightcap.AppImage").lexically_normal());
}

TEST(InstallTest, AppImageIsIgnoredWhenTheExecutableIsElsewhere) {
    TempDir temp;
    const fs::path image = temp.path() / "Nightcap.AppImage";
    testing::put(image, "image");
    const ScopedVariable appimage("APPIMAGE", image.string());
    const ScopedVariable appdir("APPDIR", temp.path().string());
    EXPECT_EQ(install_identity(), this_executable());
}

TEST(InstallTest, RelativeOrMissingAppDirIsIgnored) {
    TempDir temp;
    const fs::path image = temp.path() / "Nightcap.AppImage";
    testing::put(image, "image");
    {
        const ScopedVariable appimage("APPIMAGE", "Nightcap.AppImage");
        const ScopedVariable appdir("APPDIR", this_executable().parent_path().string());
        EXPECT_EQ(install_identity(), this_executable());
    }
    {
        const ScopedVariable appimage("APPIMAGE", image.string());
        const ScopedVariable appdir("APPDIR", (temp.path() / "missing").string());
        EXPECT_EQ(install_identity(), this_executable());
    }
}

}
}
