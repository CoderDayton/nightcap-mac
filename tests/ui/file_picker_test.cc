// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <QString>
#include <QStringList>

#include "bridge/file_picker.h"

namespace nightcap::ui {
namespace {

TEST(FilePicker, ANameFilterSplitsIntoItsNameAndPatterns) {
    const NameFilter fonts = ParseNameFilter(QStringLiteral("Fonts (*.ttf *.otf)"));
    EXPECT_EQ(fonts.name, QStringLiteral("Fonts"));
    EXPECT_EQ(fonts.patterns, (QStringList{QStringLiteral("*.ttf"), QStringLiteral("*.otf")}));

    const NameFilter bare = ParseNameFilter(QStringLiteral("*.zip"));
    EXPECT_EQ(bare.name, QStringLiteral("*.zip"));
    EXPECT_EQ(bare.patterns, QStringList{QStringLiteral("*.zip")});
}

TEST(FilePicker, KdialogGetsATitleAndItsOwnFilterFormat) {
    const PickRequest fonts{QStringLiteral("Choose a Font"), {QStringLiteral("Fonts (*.ttf *.otf)")}, false};
    EXPECT_EQ(KdialogArguments(fonts, QStringLiteral("/home/me")),
              (QStringList{
                  QStringLiteral("--title"), QStringLiteral("Choose a Font"), QStringLiteral("--getopenfilename"),
                  QStringLiteral("/home/me"), QStringLiteral("*.ttf *.otf|Fonts")}));

    const PickRequest folder{QStringLiteral("Import Skies"), {}, true};
    EXPECT_EQ(KdialogArguments(folder, QStringLiteral("/home/me")),
              (QStringList{
                  QStringLiteral("--title"), QStringLiteral("Import Skies"), QStringLiteral("--getexistingdirectory"),
                  QStringLiteral("/home/me")}));
}

TEST(FilePicker, ZenityGetsOneFileFilterPerNameFilter) {
    const PickRequest sounds{
        QStringLiteral("Choose a Sound"),
        {QStringLiteral("Sounds (*.ogg *.mp3 *.wav)"), QStringLiteral("All files (*)")},
        false};
    EXPECT_EQ(ZenityArguments(sounds), (QStringList{
                                           QStringLiteral("--file-selection"), QStringLiteral("--title=Choose a Sound"),
                                           QStringLiteral("--file-filter=Sounds | *.ogg *.mp3 *.wav"),
                                           QStringLiteral("--file-filter=All files | *")}));

    const PickRequest folder{QStringLiteral("Import Skies"), {}, true};
    EXPECT_EQ(ZenityArguments(folder), (QStringList{
                                           QStringLiteral("--file-selection"), QStringLiteral("--title=Import Skies"),
                                           QStringLiteral("--directory")}));
}

TEST(FilePicker, WithoutAPortalPickerTheDesktopsOwnProgramComesFirst) {
    EXPECT_EQ(FallbackFor(QStringLiteral("KDE"), true, true), FallbackPicker::kKdialog);
    EXPECT_EQ(FallbackFor(QStringLiteral("Hyprland"), true, true), FallbackPicker::kZenity);
    EXPECT_EQ(FallbackFor(QStringLiteral("niri"), true, false), FallbackPicker::kKdialog);
    EXPECT_EQ(FallbackFor(QStringLiteral("KDE"), false, true), FallbackPicker::kZenity);
    EXPECT_EQ(FallbackFor(QStringLiteral("sway"), false, false), FallbackPicker::kQt);
}

}  // namespace
}  // namespace nightcap::ui
