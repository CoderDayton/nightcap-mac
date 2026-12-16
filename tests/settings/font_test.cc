// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include "nightcap/settings/font.h"
#include "support/scratch.h"

namespace nightcap::settings {
namespace {

namespace fs = std::filesystem;

std::optional<fs::path> SystemFont() {
    std::error_code error;
    for (const char* root : {"/usr/share/fonts", "/usr/local/share/fonts"}) {
        for (fs::recursive_directory_iterator it(root, error), end; !error && it != end; it.increment(error)) {
            if (it->path().extension() == ".ttf") return it->path();
        }
    }
    return std::nullopt;
}

TEST(FontTest, OnlyAFontFontconfigCanReadIsAccepted) {
    test_support::ScratchDir scratch;
    test_support::WriteFile(scratch.path() / "fake.ttf", "not a font");
    EXPECT_EQ(FontFamily(scratch.path() / "fake.ttf").error().message, "fake.ttf is not a font Nightcap can read.");
    EXPECT_FALSE(FontFamily(scratch.path() / "notes.txt").has_value());
    EXPECT_FALSE(CurrentFont(scratch.path() / "fonts"));
}

TEST(FontTest, InstallingAFontReportsItsFamilyAndRemovingItClearsIt) {
    const std::optional<fs::path> font = SystemFont();
    if (!font) GTEST_SKIP() << "no .ttf font on this system";
    test_support::ScratchDir scratch;
    const fs::path dir = scratch.path() / "fonts";
    Result<InstalledFont> installed = InstallFont(*font, dir);
    ASSERT_TRUE(installed.has_value()) << installed.error().message;
    EXPECT_FALSE(installed->family.empty());
    ASSERT_TRUE(CurrentFont(dir));
    EXPECT_EQ(CurrentFont(dir)->family, installed->family);
    ASSERT_TRUE(RemoveFont(dir).has_value());
    EXPECT_FALSE(CurrentFont(dir));
}

}
}
