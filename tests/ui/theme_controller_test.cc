// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QGuiApplication>
#include <QSignalSpy>
#include <QStyleHints>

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
