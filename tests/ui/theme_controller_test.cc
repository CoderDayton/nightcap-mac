// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QGuiApplication>
#include <QSignalSpy>
#include <QStyleHints>

#include "app/identity.h"
#include "bridge/theme_controller.h"
#include "ui/bridge_fixture.h"

namespace nightcap::ui::testing {
namespace {

using test_support::ReadFile;
using test_support::WriteFile;

class ThemeControllerTest : public BridgeTest {
protected:
    ThemeController& Open(std::string_view initial) {
        WriteFile(config_file(), initial);
        Backend& backend = Start();
        EXPECT_TRUE(backend.config()->ready()) << backend.config()->problem().toStdString();
        return *backend.theme();
    }
};

TEST_F(ThemeControllerTest, TheBuiltInThemesAreOfferedAndNightcapIsTheDefault) {
    ThemeController& theme = Open("version: 1\n");
    QStringList ids;
    for (const QVariant& entry : theme.themes()) ids.append(entry.toMap().value(QStringLiteral("id")).toString());
    EXPECT_EQ(ids, (QStringList{QStringLiteral("nightcap"), QStringLiteral("desktop")}));
    EXPECT_EQ(theme.current(), QStringLiteral("nightcap"));
}

// ApplyColors announces every new palette this way, the desktop's new accent included.
TEST_F(ThemeControllerTest, NewDesktopColorsRedrawTheTiles) {
    ThemeController& theme = Open("version: 1\n");
    QSignalSpy changed(&theme, &ThemeController::changed);
    QEvent repainted(QEvent::ApplicationPaletteChange);
    QCoreApplication::sendEvent(QGuiApplication::styleHints(), &repainted);
    EXPECT_EQ(changed.count(), 1);
}

TEST_F(ThemeControllerTest, NIGHTCAP_LAUNCHER_THEMEWinsOverTheFileUntilATileIsPicked) {
    WriteFile(config_file(), "version: 1\nlauncher:\n  theme: nightcap\n");
    ThemeController& theme = *Start([](BackendOptions& options) { options.theme_override = "desktop"; }).theme();
    EXPECT_EQ(theme.current(), QStringLiteral("desktop"));
    ASSERT_TRUE(theme.choose(QStringLiteral("nightcap")));
    EXPECT_EQ(theme.current(), QStringLiteral("nightcap"));
}

TEST(ThemeOverride, ComesFromTheEnvironment) {
    struct Fake : runtime::Environment {
        std::optional<std::string> Get(std::string_view name) const override {
            if (name == "NIGHTCAP_LAUNCHER_THEME") return "desktop";
            if (name == "HOME") return "/nonexistent";
            return std::nullopt;
        }
    };
    EXPECT_EQ(BackendOptions::FromEnvironment(Fake()).theme_override, "desktop");
}

// Colors on, as in the launcher window; the application's palette is put back for the tests after.
class AccentTest : public ThemeControllerTest {
protected:
    void TearDown() override {
        UseAccent(QColor());
        UseOwnColors(false);
        ThemeControllerTest::TearDown();
    }
};

TEST_F(AccentTest, TheThemesOwnAccentIsTheDefaultAndSwatchesAreOffered) {
    ThemeController& theme = Open("version: 1\n");
    EXPECT_EQ(theme.accent(), QString());
    EXPECT_EQ(theme.themeAccent(), kNightcapAccent);
    ASSERT_GE(theme.accents().size(), 4);
    for (const QVariant& entry : theme.accents()) {
        const QVariantMap swatch = entry.toMap();
        EXPECT_FALSE(swatch.value(QStringLiteral("name")).toString().isEmpty());
        EXPECT_TRUE(QColor::isValidColorName(swatch.value(QStringLiteral("color")).toString()));
    }
}

TEST_F(AccentTest, ChoosingAnAccentSavesItAndColorsTheLauncherWithReadableText) {
    ThemeController& theme = Open("version: 1\n");
    theme.FollowWithColors();
    QSignalSpy changed(&theme, &ThemeController::changed);

    ASSERT_TRUE(theme.chooseAccent(QStringLiteral("#E0A030")));
    EXPECT_EQ(theme.accent(), QStringLiteral("#e0a030"));
    EXPECT_GE(changed.count(), 1);
    const std::string saved = ReadFile(config_file());
    EXPECT_NE(saved.find("accent: \"#e0a030\""), std::string::npos) << saved;
    EXPECT_EQ(QGuiApplication::palette().color(QPalette::Highlight), QColor(0xe0, 0xa0, 0x30));
    // Light amber takes dark text, deep blue light text.
    EXPECT_LT(QGuiApplication::palette().color(QPalette::HighlightedText).lightness(), 128);
    ASSERT_TRUE(theme.chooseAccent(QStringLiteral("#1f4fa0")));
    EXPECT_GT(QGuiApplication::palette().color(QPalette::HighlightedText).lightness(), 128);

    // Empty is the theme's own again; the theme's tiles never take the chosen accent.
    ASSERT_TRUE(theme.chooseAccent(QString()));
    EXPECT_EQ(QGuiApplication::palette().color(QPalette::Highlight), kNightcapAccent);
    EXPECT_FALSE(theme.chooseAccent(QStringLiteral("blue")));
    EXPECT_EQ(theme.accent(), QString());
}

TEST_F(AccentTest, TheAccentStaysWhenTheThemeChanges) {
    ThemeController& theme = Open("version: 1\nlauncher:\n  accent: \"#1f9e8f\"\n");
    theme.FollowWithColors();
    EXPECT_EQ(QGuiApplication::palette().color(QPalette::Highlight), QColor(0x1f, 0x9e, 0x8f));
    ASSERT_TRUE(theme.choose(QStringLiteral("desktop")));
    EXPECT_EQ(QGuiApplication::palette().color(QPalette::Highlight), QColor(0x1f, 0x9e, 0x8f));
    for (const QVariant& entry : theme.themes()) {
        EXPECT_NE(entry.toMap().value(QStringLiteral("accent")).value<QColor>(), QColor(0x1f, 0x9e, 0x8f));
    }
}

TEST_F(AccentTest, NIGHTCAP_LAUNCHER_ACCENTWinsOverTheFileUntilASwatchIsPicked) {
    WriteFile(config_file(), "version: 1\nlauncher:\n  accent: \"#1f9e8f\"\n");
    ThemeController& theme = *Start([](BackendOptions& options) { options.accent_override = "#d4507f"; }).theme();
    EXPECT_EQ(theme.accent(), QStringLiteral("#d4507f"));
    ASSERT_TRUE(theme.chooseAccent(QStringLiteral("#1f9e8f")));
    EXPECT_EQ(theme.accent(), QStringLiteral("#1f9e8f"));
}

TEST(AccentOverride, ComesFromTheEnvironment) {
    struct Fake : runtime::Environment {
        std::optional<std::string> Get(std::string_view name) const override {
            if (name == "NIGHTCAP_LAUNCHER_ACCENT") return "#D4507F";
            if (name == "HOME") return "/nonexistent";
            return std::nullopt;
        }
    };
    EXPECT_EQ(BackendOptions::FromEnvironment(Fake()).accent_override, "#d4507f");
}

TEST_F(ThemeControllerTest, DesktopColorsFromBeforeThemesPickTheDesktopTheme) {
    ThemeController& theme = Open("version: 1\nlauncher:\n  desktop_colors: true\n");
    EXPECT_EQ(theme.current(), QStringLiteral("desktop"));
    // Choosing a theme takes the old key out of the file.
    ASSERT_TRUE(theme.choose(QStringLiteral("nightcap")));
    const std::string saved = ReadFile(config_file());
    EXPECT_EQ(saved.find("  desktop_colors:"), std::string::npos) << saved;
    EXPECT_EQ(theme.current(), QStringLiteral("nightcap"));
}

TEST_F(ThemeControllerTest, ChoosingAThemeSavesItAndAnUnknownOneFallsBackToNightcap) {
    ThemeController& theme = Open("version: 1\nlauncher:\n  corner_radius: 12\n");
    QSignalSpy changed(&theme, &ThemeController::changed);
    EXPECT_FALSE(theme.choose(QStringLiteral("nope")));
    EXPECT_EQ(changed.count(), 0);
    ASSERT_TRUE(theme.choose(QStringLiteral("desktop")));
    EXPECT_EQ(theme.current(), QStringLiteral("desktop"));
    EXPECT_EQ(changed.count(), 1);
    const std::string saved = ReadFile(config_file());
    EXPECT_NE(saved.find("theme: desktop"), std::string::npos) << saved;
    // A tweak made before stays a tweak.
    EXPECT_NE(saved.find("corner_radius: 12"), std::string::npos) << saved;

    EXPECT_EQ(Open("version: 1\nlauncher:\n  theme: gone\n").current(), QStringLiteral("nightcap"));
}

}
}
