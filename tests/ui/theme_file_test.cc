// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include "bridge/theme_file.h"

namespace nightcap::ui::testing {
namespace {

QByteArray Theme(const char* settings) {
    return QByteArray(R"({"format": 1, "name": "Deep water", "settings": {)") + settings + "}}";
}

std::string Refusal(const QByteArray& json) {
    const Result<ThemeFile> parsed = ParseThemeFile(json);
    return parsed ? std::string("accepted") : parsed.error().message;
}

TEST(ThemeFile, ReadsWhatItWrites) {
    ThemeFile theme;
    theme.name = QStringLiteral("Deep water");
    theme.values = {{"desktop_colors", "true"}, {"accent", "#1f9e8f"},
                    {"background", "picture"},  {"background_file", "/home/me/Pictures/sea.webp"},
                    {"background_dim", "40"},   {"blur_desktop", "true"},
                    {"corner_radius", "12"}};

    const QByteArray written = WriteThemeFile(theme);
    const Result<ThemeFile> read = ParseThemeFile(written);
    ASSERT_TRUE(read) << read.error().message;
    EXPECT_EQ(read->name, theme.name);
    EXPECT_EQ(read->values, theme.values);
    // Numbers and switches are written as JSON's own, so a theme reads naturally when opened.
    EXPECT_NE(written.indexOf(R"("corner_radius": 12)"), -1) << written.toStdString();
    EXPECT_NE(written.indexOf(R"("blur_desktop": true)"), -1) << written.toStdString();
}

TEST(ThemeFile, AcceptsAMinimalTheme) {
    const Result<ThemeFile> read = ParseThemeFile(R"({"format": 1, "name": "  Plain   one "})");
    ASSERT_TRUE(read) << read.error().message;
    EXPECT_EQ(read->name, QStringLiteral("Plain one"));
    EXPECT_TRUE(read->values.empty());
}

TEST(ThemeFile, RefusesValuesConfigWouldRefuse) {
    EXPECT_EQ(Refusal(Theme(R"("background": "scene", "background_scene": "abyss", "corner_radius": 20)")), "accepted");
    EXPECT_NE(Refusal(Theme(R"("corner_radius": 99)")), "accepted");
    EXPECT_NE(Refusal(Theme(R"("corner_radius": 7.5)")), "accepted");
    EXPECT_NE(Refusal(Theme(R"("background": "video")")), "accepted");
    EXPECT_NE(Refusal(Theme(R"("background_scene": "nope")")), "accepted");
    EXPECT_NE(Refusal(Theme(R"("blur_desktop": "yes")")), "accepted");
    EXPECT_NE(Refusal(Theme(R"("accent": "red")")), "accepted");
    EXPECT_NE(Refusal(Theme(R"("background_file": "sea.png")")), "accepted");
    EXPECT_NE(Refusal(Theme(R"("background": "none\nlauncher:\n  x: 1")")), "accepted");
}

TEST(ThemeFile, RefusesSettingsThemesDontCarry) {
    EXPECT_NE(Refusal(Theme(R"("text_size": 120)")).find("text_size"), std::string::npos);
    EXPECT_NE(Refusal(Theme(R"("renderer": "gpu")")).find("renderer"), std::string::npos);
}

TEST(ThemeFile, RefusesWhatIsntATheme) {
    EXPECT_NE(Refusal("[]"), "accepted");
    EXPECT_NE(Refusal("{"), "accepted");
    EXPECT_NE(Refusal(R"({"name": "No format"})"), "accepted");
    EXPECT_NE(Refusal(R"({"format": 2, "name": "Later"})").find("newer"), std::string::npos);
    EXPECT_NE(Refusal(R"({"format": 1, "name": "   "})"), "accepted");
    EXPECT_NE(Refusal(R"({"format": 1, "name": "x", "script": "rm"})").find("script"), std::string::npos);
    EXPECT_NE(Refusal(QByteArray(R"({"format": 1, "name": ")") + QByteArray(49, 'a') + R"("})"), "accepted");
    EXPECT_NE(Refusal(QByteArray(R"({"format": 1, "name": "a)") + "\x07" + R"("})"), "accepted");
    EXPECT_NE(Refusal(QByteArray(R"({"format": 1, "name": ")") + QByteArray(kMaximumThemeJson, 'a') + R"("})"),
              "accepted");
}

}
}
