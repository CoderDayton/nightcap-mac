// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <QImage>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <filesystem>

#include "bridge/app_icon_controller.h"

namespace nightcap::ui {
namespace {

namespace fs = std::filesystem;

constexpr const char* kName = "io.github.CoderDayton.nightcap-mac";
const QString kPaper = QStringLiteral("midnight");
const QString kSelected = QStringLiteral("selected");

class AppIconTest : public ::testing::Test {
protected:
    fs::path Root() const { return fs::path(dir_.path().toStdString()) / "icons/hicolor"; }
    fs::path Choice() const { return fs::path(dir_.path().toStdString()) / "data/app-icon"; }
    fs::path Png(int size) const {
        return Root() / (std::to_string(size) + "x" + std::to_string(size)) / "apps" / (std::string(kName) + ".png");
    }
    fs::path Svg() const { return Root() / "scalable/apps" / (std::string(kName) + ".svg"); }

    QTemporaryDir dir_;
};

TEST_F(AppIconTest, StartsOnTheDefaultWithNothingWritten) {
    AppIconController icons(Root(), Choice(), kName, kPaper);
    EXPECT_EQ(icons.current(), "midnight");
    EXPECT_FALSE(fs::exists(Root()));
}

TEST_F(AppIconTest, OffersEveryChoiceWithAPreviewThatLoads) {
    AppIconController icons(Root(), Choice(), kName, kPaper);
    ASSERT_GE(icons.choices().size(), 2);
    for (const QVariant& entry : icons.choices()) {
        const QString source = entry.toMap().value("source").toString();
        EXPECT_FALSE(QImage(source.mid(3)).isNull()) << source.toStdString();
    }
}

TEST_F(AppIconTest, OffersTheFacetLogoInEveryColour) {
    AppIconController icons(Root(), Choice(), kName, kPaper);
    for (const char* id : {"facet", "facet-deep-violet", "facet-amethyst", "facet-black", "facet-lavender"}) {
        EXPECT_TRUE(icons.choose(id)) << id;
        EXPECT_FALSE(QImage(icons.source().mid(3)).isNull()) << id;
    }
}

TEST_F(AppIconTest, AChoiceFillsEverySizeTheDesktopLooksFor) {
    AppIconController icons(Root(), Choice(), kName, kPaper);
    QSignalSpy applied(&icons, &AppIconController::applied);
    ASSERT_TRUE(icons.choose("orchid"));
    EXPECT_EQ(icons.current(), "orchid");
    EXPECT_EQ(applied.count(), 1);
    EXPECT_TRUE(fs::exists(Svg()));
    for (int size : {16, 22, 24, 32, 36, 48, 64, 72, 96, 128, 192, 256, 512}) {
        const QImage image(QString::fromStdString(Png(size).string()));
        ASSERT_FALSE(image.isNull()) << size;
        EXPECT_EQ(image.size(), QSize(size, size));
    }
}

TEST_F(AppIconTest, TheSourceShowsTheChosenIcon) {
    AppIconController icons(Root(), Choice(), kName, kPaper);
    EXPECT_EQ(icons.source(), "qrc:/qt/qml/Nightcap/app_icons/midnight.svg");
    QSignalSpy changed(&icons, &AppIconController::changed);
    ASSERT_TRUE(icons.choose("orchid"));
    EXPECT_EQ(icons.source(), "qrc:/qt/qml/Nightcap/app_icons/orchid.svg");
    EXPECT_EQ(changed.count(), 1);
    EXPECT_FALSE(QImage(icons.source().mid(3)).isNull());
}

TEST_F(AppIconTest, TheChoiceIsRememberedAcrossStarts) {
    {
        AppIconController(Root(), Choice(), kName, kPaper).choose("capped-n");
    }
    EXPECT_EQ(AppIconController(Root(), Choice(), kName, kPaper).current(), "capped-n");
}

TEST_F(AppIconTest, TheDefaultRemovesOnlyNightcapsIcons) {
    AppIconController icons(Root(), Choice(), kName, kPaper);
    ASSERT_TRUE(icons.choose("lavender"));
    const fs::path other = Root() / "48x48/apps/other.png";
    fs::copy_file(Png(48), other);
    ASSERT_TRUE(icons.choose("midnight"));
    EXPECT_EQ(icons.current(), "midnight");
    EXPECT_FALSE(fs::exists(Svg()));
    EXPECT_FALSE(fs::exists(Png(48)));
    EXPECT_FALSE(fs::exists(Choice()));
    EXPECT_TRUE(fs::exists(other));
}

TEST_F(AppIconTest, TheDefaultPutsBackTheAppImagesIconWhileItsMenuEntryExists) {
    const fs::path base(dir_.path().toStdString());
    const fs::path entry = base / "applications/io.github.CoderDayton.nightcap-mac.appimage.desktop";
    const fs::path bundled = base / "mount/io.github.CoderDayton.nightcap-mac.svg";
    fs::create_directories(bundled.parent_path());
    ASSERT_TRUE(QFile::copy(":/qt/qml/Nightcap/app_icons/midnight.svg", QString::fromStdString(bundled.string())));
    AppIconController icons(Root(), Choice(), kName, kPaper);
    icons.KeepDefaultFor(entry, bundled);
    ASSERT_TRUE(icons.choose("orchid"));
    ASSERT_TRUE(icons.choose("midnight"));
    EXPECT_FALSE(fs::exists(Svg())) << "no entry, so no icon is kept";
    fs::create_directories(entry.parent_path());
    QFile written(QString::fromStdString(entry.string()));
    ASSERT_TRUE(written.open(QIODevice::WriteOnly));
    written.close();
    ASSERT_TRUE(icons.choose("orchid"));
    ASSERT_TRUE(icons.choose("midnight"));
    ASSERT_TRUE(fs::exists(Svg()));
    EXPECT_EQ(fs::file_size(Svg()), fs::file_size(bundled));
    EXPECT_FALSE(fs::exists(Png(48)));
}

TEST_F(AppIconTest, StudioKeepsItsOwnChoiceAndDefault) {
    const std::string studio = std::string(kName) + "-studio";
    const fs::path studio_choice = Choice().parent_path() / "studio-app-icon";
    AppIconController player(Root(), Choice(), kName, kPaper);
    AppIconController icons(Root(), studio_choice, studio, kSelected);
    EXPECT_EQ(icons.current(), "selected");
    EXPECT_FALSE(QImage(icons.source().mid(3)).isNull());
    EXPECT_EQ(icons.choices().size(), player.choices().size());
    ASSERT_TRUE(icons.choose("facet"));
    EXPECT_TRUE(fs::exists(Root() / "scalable/apps" / (studio + ".svg")));
    EXPECT_TRUE(fs::exists(Root() / "48x48/apps" / (studio + ".png")));
    EXPECT_FALSE(fs::exists(Svg())) << "the Player's files are its own";
    EXPECT_FALSE(fs::exists(Choice()));
    EXPECT_EQ(AppIconController(Root(), studio_choice, studio, kSelected).current(), "facet");
    ASSERT_TRUE(icons.choose("midnight"));
    EXPECT_TRUE(fs::exists(Root() / "scalable/apps" / (studio + ".svg"))) << "Paper is a choice here, not the default";
    ASSERT_TRUE(icons.choose("selected"));
    EXPECT_FALSE(fs::exists(Root() / "scalable/apps" / (studio + ".svg")));
    EXPECT_EQ(player.current(), "midnight");
}

TEST_F(AppIconTest, RejectsAnUnknownChoice) {
    AppIconController icons(Root(), Choice(), kName, kPaper);
    EXPECT_FALSE(icons.choose("../../evil"));
    EXPECT_EQ(icons.current(), "midnight");
    EXPECT_FALSE(fs::exists(Root()));
}

TEST_F(AppIconTest, ARememberedChoiceWhoseFilesAreGoneFallsBack) {
    {
        AppIconController(Root(), Choice(), kName, kPaper).choose("amethyst");
    }
    fs::remove(Svg());
    EXPECT_EQ(AppIconController(Root(), Choice(), kName, kPaper).current(), "midnight");
}

}
}
