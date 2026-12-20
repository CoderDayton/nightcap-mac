// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QGuiApplication>
#include <QImage>
#include <QSignalSpy>
#include <QStyleHints>
#include <QUrl>

#include <filesystem>

#include "app/identity.h"
#include "bridge/config_controller.h"
#include "bridge/theme_controller.h"
#include "bridge/value_convert.h"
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
    EXPECT_EQ(ids, QStringList{QStringLiteral("nightcap")});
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

TEST_F(AccentTest, StudiosSideHasTheBlueUntilAnAccentIsPicked) {
    ThemeController& theme = Open("version: 1\n");
    theme.FollowWithColors();
    theme.SetStudio(true);
    EXPECT_EQ(theme.themeAccent(), kStudioAccent);
    EXPECT_EQ(QGuiApplication::palette().color(QPalette::Highlight), kStudioAccent);
    EXPECT_EQ(theme.themes().front().toMap().value(QStringLiteral("accent")).value<QColor>(), kStudioAccent);
    ASSERT_TRUE(theme.chooseAccent(QStringLiteral("#e0a030")));
    EXPECT_EQ(QGuiApplication::palette().color(QPalette::Highlight), QColor(0xe0, 0xa0, 0x30));
    ASSERT_TRUE(theme.chooseAccent(QString()));
    // Desktop colors at a stock blue: the violet that stands in for it turns blue too.
    ASSERT_EQ(DesktopPalette().color(QPalette::Highlight), kNightcapAccent);
    SettingItem* colors = backend_->config()->item(QStringLiteral("launcher.desktop_colors"));
    ASSERT_TRUE(colors->set(true));
    EXPECT_EQ(QGuiApplication::palette().color(QPalette::Highlight), kStudioAccent);
    ASSERT_TRUE(colors->set(false));
    theme.SetStudio(false);
    EXPECT_EQ(QGuiApplication::palette().color(QPalette::Highlight), kNightcapAccent);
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

TEST_F(AccentTest, AThemeBringsItsAccentAndABuiltInOneThePalettes) {
    ThemeController& theme = Open("version: 1\nlauncher:\n  accent: \"#1f9e8f\"\n");
    theme.FollowWithColors();
    const QString id = theme.saveAs(QStringLiteral("Teal"), QImage());
    ASSERT_FALSE(id.isEmpty()) << theme.problem().toStdString();
    EXPECT_EQ(theme.themes().back().toMap().value(QStringLiteral("accent")).value<QColor>(), QColor(0x1f, 0x9e, 0x8f));

    ASSERT_TRUE(theme.choose(QStringLiteral("nightcap")));
    EXPECT_EQ(theme.accent(), QString());
    EXPECT_EQ(QGuiApplication::palette().color(QPalette::Highlight), kNightcapAccent);
    ASSERT_TRUE(theme.choose(id));
    EXPECT_EQ(QGuiApplication::palette().color(QPalette::Highlight), QColor(0x1f, 0x9e, 0x8f));
}

TEST_F(AccentTest, TheDesktopColorsSwitchRecolorsTheLauncherAndItsTiles) {
    ThemeController& theme = Open("version: 1\n");
    theme.FollowWithColors();
    const auto tile = [&] { return theme.themes().front().toMap().value(QStringLiteral("window")).value<QColor>(); };
    ASSERT_NE(NightcapPalette().color(QPalette::Window), DesktopPalette().color(QPalette::Window));
    EXPECT_EQ(QGuiApplication::palette().color(QPalette::Window), NightcapPalette().color(QPalette::Window));
    EXPECT_EQ(tile(), NightcapPalette().color(QPalette::Window));

    SettingItem* colors = backend_->config()->item(QStringLiteral("launcher.desktop_colors"));
    ASSERT_TRUE(colors->set(true));
    EXPECT_EQ(QGuiApplication::palette().color(QPalette::Window), DesktopPalette().color(QPalette::Window));
    EXPECT_EQ(tile(), DesktopPalette().color(QPalette::Window));
    ASSERT_TRUE(colors->set(false));
    EXPECT_EQ(QGuiApplication::palette().color(QPalette::Window), NightcapPalette().color(QPalette::Window));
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

TEST_F(ThemeControllerTest, ThemesLeaveTheDesktopColorsSwitchAlone) {
    ThemeController& theme = Open("version: 1\nlauncher:\n  desktop_colors: true\n");
    EXPECT_EQ(theme.current(), QStringLiteral("nightcap"));
    ASSERT_TRUE(theme.choose(QStringLiteral("nightcap")));
    EXPECT_NE(ReadFile(config_file()).find("desktop_colors: true"), std::string::npos);
}

TEST_F(ThemeControllerTest, ChoosingAThemeWritesItsSettingsAsOneUndoStep) {
    ThemeController& theme = Open("version: 1\nlauncher:\n  corner_radius: 12\n  window_opacity: 80\n");
    EXPECT_EQ(theme.current(), QString());
    QSignalSpy changed(&theme, &ThemeController::changed);
    EXPECT_FALSE(theme.choose(QStringLiteral("nope")));
    EXPECT_EQ(changed.count(), 0);

    ASSERT_TRUE(theme.choose(QStringLiteral("nightcap")));
    EXPECT_EQ(theme.current(), QStringLiteral("nightcap"));
    EXPECT_EQ(changed.count(), 1);
    const std::string saved = ReadFile(config_file());
    EXPECT_EQ(saved.find("\n  corner_radius:"), std::string::npos) << saved;
    EXPECT_EQ(saved.find("\n  window_opacity:"), std::string::npos) << saved;

    ASSERT_TRUE(backend_->config()->undo());
    EXPECT_EQ(theme.current(), QString());
    const std::string undone = ReadFile(config_file());
    EXPECT_NE(undone.find("corner_radius: 12"), std::string::npos) << undone;
    EXPECT_NE(undone.find("window_opacity: 80"), std::string::npos) << undone;
}

class UserThemeTest : public ThemeControllerTest {
protected:
    settings::Value Get(std::string_view key) const { return backend_->config()->editor()->Get(key); }
    std::filesystem::path themes() const { return root() / "data/themes"; }
};

TEST_F(UserThemeTest, SavingTheLookMakesAThemeTheSettingsMatch) {
    const std::string config =
        "version: 1\nlauncher:\n  background: scene\n  background_scene: abyss\n  corner_radius: 12\n"
        "  accent: \"#1f9e8f\"\n";
    ThemeController& theme = Open(config);
    EXPECT_EQ(theme.current(), QString());
    QImage preview(640, 400, QImage::Format_RGB32);
    preview.fill(Qt::darkCyan);

    const QString id = theme.saveAs(QStringLiteral("Deep water"), preview);
    ASSERT_EQ(id, QStringLiteral("deep-water")) << theme.problem().toStdString();
    EXPECT_EQ(theme.current(), id);
    // Saving writes the theme's folder and leaves config.yaml as it was.
    EXPECT_EQ(ReadFile(config_file()), config);
    const std::string json = ReadFile(themes() / "deep-water/theme.json");
    EXPECT_NE(json.find(R"("background_scene": "abyss")"), std::string::npos) << json;
    EXPECT_EQ(json.find("desktop_colors"), std::string::npos) << json;
    // Only what differs from the defaults.
    EXPECT_EQ(json.find("window_opacity"), std::string::npos) << json;

    EXPECT_EQ(QImage(ToQString(themes() / "deep-water/preview.png")).size(), QSize(320, 186));
    const QVariantMap tile = theme.themes().back().toMap();
    EXPECT_EQ(tile.value(QStringLiteral("id")).toString(), id);
    EXPECT_EQ(tile.value(QStringLiteral("name")).toString(), QStringLiteral("Deep water"));
    EXPECT_TRUE(tile.value(QStringLiteral("user")).toBool());
    EXPECT_TRUE(tile.value(QStringLiteral("thumb")).toUrl().isLocalFile());

    EXPECT_EQ(theme.saveAs(QStringLiteral("Deep water"), QImage()), QStringLiteral("deep-water-2"));
    EXPECT_EQ(theme.saveAs(QStringLiteral("Nightcap"), QImage()), QStringLiteral("nightcap-2"));
}

TEST_F(UserThemeTest, ChoosingASavedThemeBringsItsLookBack) {
    ThemeController& theme =
        Open("version: 1\nlauncher:\n  background: scene\n  background_scene: hanami\n  corner_radius: 12\n");
    const QString id = theme.saveAs(QStringLiteral("Blossom"), QImage());
    ASSERT_FALSE(id.isEmpty()) << theme.problem().toStdString();

    ASSERT_TRUE(theme.choose(QStringLiteral("nightcap")));
    EXPECT_NE(Get("launcher.background"), settings::Value(std::string("scene")));
    EXPECT_EQ(Get("launcher.corner_radius"), settings::Value(std::int64_t{7}));
    EXPECT_EQ(theme.current(), QStringLiteral("nightcap"));

    ASSERT_TRUE(theme.choose(id));
    EXPECT_EQ(Get("launcher.background"), settings::Value(std::string("scene")));
    EXPECT_EQ(Get("launcher.background_scene"), settings::Value(std::string("hanami")));
    EXPECT_EQ(Get("launcher.corner_radius"), settings::Value(std::int64_t{12}));

    backend_.reset();
    EXPECT_EQ(Start().theme()->current(), id);
    EXPECT_EQ(Get("launcher.background_scene"), settings::Value(std::string("hanami")));
}

// A picture kept from before shows nothing while the background isn't Picture, and a theme leaves it be.
TEST_F(UserThemeTest, AHiddenPictureIsLeftAlone) {
    ThemeController& theme = Open("version: 1\nlauncher:\n  background: none\n  background_file: /kept.png\n");
    EXPECT_EQ(theme.current(), QStringLiteral("nightcap"));
    ASSERT_TRUE(theme.choose(QStringLiteral("nightcap")));
    EXPECT_EQ(Get("launcher.background_file"), settings::Value(std::filesystem::path("/kept.png")));
}

TEST_F(UserThemeTest, UpdatingAThemeKeepsItsNameAndTakesTheCurrentLook) {
    ThemeController& theme = Open("version: 1\nlauncher:\n  corner_radius: 3\n");
    QImage picture(64, 40, QImage::Format_ARGB32);
    picture.fill(Qt::red);
    const QString id = theme.saveAs(QStringLiteral("Mine"), picture);
    ASSERT_FALSE(id.isEmpty());
    const auto thumb = [&] {
        return theme.themes().back().toMap().value(QStringLiteral("thumb")).toUrl().toLocalFile();
    };

    ASSERT_TRUE(backend_->config()->item(QStringLiteral("launcher.corner_radius"))->setNumber(9));
    ASSERT_EQ(theme.current(), QString());
    picture.fill(Qt::blue);
    ASSERT_TRUE(theme.update(id, picture));
    EXPECT_EQ(theme.current(), id);
    EXPECT_EQ(theme.themes().back().toMap().value(QStringLiteral("name")).toString(), QStringLiteral("Mine"));
    EXPECT_EQ(QImage(thumb()).pixelColor(160, 93), QColor(Qt::blue));

    EXPECT_FALSE(theme.update(QStringLiteral("gone"), picture));
    EXPECT_FALSE(theme.problem().isEmpty());
}

TEST_F(UserThemeTest, ThemesCanBeRenamedAndDeleted) {
    ThemeController& theme = Open("version: 1\nlauncher:\n  corner_radius: 3\n");
    const QString id = theme.saveAs(QStringLiteral("First"), QImage());
    ASSERT_FALSE(id.isEmpty());

    ASSERT_TRUE(theme.rename(id, QStringLiteral("Second")));
    EXPECT_EQ(theme.themes().back().toMap().value(QStringLiteral("name")).toString(), QStringLiteral("Second"));
    EXPECT_FALSE(theme.rename(id, QStringLiteral("   ")));
    EXPECT_FALSE(theme.problem().isEmpty());

    // Deleting the theme the settings match leaves the settings as they are.
    ASSERT_TRUE(theme.remove(id));
    EXPECT_TRUE(theme.problem().isEmpty());
    EXPECT_EQ(theme.current(), QString());
    EXPECT_EQ(Get("launcher.corner_radius"), settings::Value(std::int64_t{3}));
    EXPECT_FALSE(std::filesystem::exists(themes() / "first"));
    EXPECT_EQ(theme.themes().size(), 1);
    EXPECT_FALSE(theme.remove(id));
    EXPECT_FALSE(theme.remove(QStringLiteral("../data")));
}

TEST_F(UserThemeTest, ASavedThemePointsAtThePicture) {
    const std::filesystem::path picture = root() / "Wall.PNG";
    ThemeController& theme =
        Open("version: 1\nlauncher:\n  background: picture\n  background_file: \"" + picture.string() + "\"\n");

    const QString id = theme.saveAs(QStringLiteral("Wall"), QImage());
    ASSERT_EQ(id, QStringLiteral("wall")) << theme.problem().toStdString();
    EXPECT_EQ(std::filesystem::directory_iterator(themes() / "wall")->path().filename(), "theme.json");
    const std::string json = ReadFile(themes() / "wall/theme.json");
    EXPECT_NE(json.find(picture.string()), std::string::npos) << json;

    ASSERT_TRUE(theme.choose(QStringLiteral("nightcap")));
    ASSERT_TRUE(
        backend_->config()->item(QStringLiteral("launcher.background_file"))->set(QStringLiteral("/other.png")));
    ASSERT_TRUE(theme.choose(id));
    EXPECT_EQ(Get("launcher.background_file"), settings::Value(picture));
}

TEST_F(UserThemeTest, APictureBackgroundWithNoPictureIsntSaved) {
    ThemeController& theme = Open("version: 1\nlauncher:\n  background: picture\n");
    EXPECT_EQ(theme.saveAs(QStringLiteral("Gone"), QImage()), QString());
    EXPECT_FALSE(theme.problem().isEmpty());
    EXPECT_FALSE(std::filesystem::exists(themes() / "gone"));
}

TEST_F(UserThemeTest, BrokenThemeFoldersAreSkipped) {
    WriteFile(themes() / "broken/theme.json", R"({"format": 1, "name": "Broken", "settings": {"corner_radius": 99}})");
    WriteFile(themes() / "fine/theme.json", R"({"format": 1, "name": "Fine", "settings": {"corner_radius": 2}})");
    WriteFile(themes() / "Bad Name/theme.json", R"({"format": 1, "name": "Bad"})");
    std::filesystem::create_directory_symlink(themes() / "fine", themes() / "linked");
    ThemeController& theme = Open("version: 1\n");
    QStringList ids;
    for (const QVariant& entry : theme.themes()) ids.append(entry.toMap().value(QStringLiteral("id")).toString());
    EXPECT_EQ(ids, (QStringList{QStringLiteral("nightcap"), QStringLiteral("fine")}));
    ASSERT_TRUE(theme.choose(QStringLiteral("fine")));
    EXPECT_EQ(Get("launcher.corner_radius"), settings::Value(std::int64_t{2}));
}

}
}
