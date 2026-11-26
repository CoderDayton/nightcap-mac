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
  AppIconController icons(Root(), Choice());
  EXPECT_EQ(icons.current(), "midnight");
  EXPECT_FALSE(fs::exists(Root()));
}

TEST_F(AppIconTest, OffersEveryChoiceWithAPreviewThatLoads) {
  AppIconController icons(Root(), Choice());
  ASSERT_GE(icons.choices().size(), 2);
  for (const QVariant& entry : icons.choices()) {
    const QString source = entry.toMap().value("source").toString();
    EXPECT_FALSE(QImage(source.mid(3)).isNull()) << source.toStdString();
  }
}

TEST_F(AppIconTest, AChoiceFillsEverySizeTheDesktopLooksFor) {
  AppIconController icons(Root(), Choice());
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

TEST_F(AppIconTest, TheChoiceIsRememberedAcrossStarts) {
  { AppIconController(Root(), Choice()).choose("capped-n"); }
  EXPECT_EQ(AppIconController(Root(), Choice()).current(), "capped-n");
}

TEST_F(AppIconTest, TheDefaultRemovesOnlyNightcapsIcons) {
  AppIconController icons(Root(), Choice());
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

TEST_F(AppIconTest, RejectsAnUnknownChoice) {
  AppIconController icons(Root(), Choice());
  EXPECT_FALSE(icons.choose("../../evil"));
  EXPECT_EQ(icons.current(), "midnight");
  EXPECT_FALSE(fs::exists(Root()));
}

TEST_F(AppIconTest, ARememberedChoiceWhoseFilesAreGoneFallsBack) {
  { AppIconController(Root(), Choice()).choose("amethyst"); }
  fs::remove(Svg());
  EXPECT_EQ(AppIconController(Root(), Choice()).current(), "midnight");
}

}
}
