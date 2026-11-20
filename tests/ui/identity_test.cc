// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <QGuiApplication>
#include <QPalette>
#include <QStyleHints>

#include "app/identity.h"

namespace nightcap::ui {
namespace {

constexpr QColor kLight(0xfa, 0xf9, 0xf8);
constexpr QColor kDark(0x1d, 0x20, 0x23);

TEST(ColorScheme, ADarkDesktopWithALightPaletteGetsADarkPalette) {
  const std::optional<QPalette> palette = PaletteFor(Qt::ColorScheme::Dark, QPalette(kLight));
  ASSERT_TRUE(palette);
  EXPECT_LT(palette->color(QPalette::Window).lightness(), 128);
  EXPECT_GT(palette->color(QPalette::WindowText).lightness(), 128);
  EXPECT_GT(palette->color(QPalette::Text).lightness(), palette->color(QPalette::Base).lightness());
}

TEST(ColorScheme, ALightDesktopWithADarkPaletteGetsALightPalette) {
  const std::optional<QPalette> palette = PaletteFor(Qt::ColorScheme::Light, QPalette(kDark));
  ASSERT_TRUE(palette);
  EXPECT_GT(palette->color(QPalette::Window).lightness(), 128);
  EXPECT_LT(palette->color(QPalette::WindowText).lightness(), 128);
}

TEST(ColorScheme, APaletteThatMatchesTheDesktopIsKept) {
  EXPECT_FALSE(PaletteFor(Qt::ColorScheme::Dark, QPalette(kDark)));
  EXPECT_FALSE(PaletteFor(Qt::ColorScheme::Light, QPalette(kLight)));
  EXPECT_FALSE(PaletteFor(Qt::ColorScheme::Unknown, QPalette(kDark)));
  EXPECT_FALSE(PaletteFor(Qt::ColorScheme::Unknown, QPalette(kLight)));
}

TEST(ColorScheme, TheAppMatchesTheDesktop) {
  const Qt::ColorScheme scheme = QGuiApplication::styleHints()->colorScheme();
  if (scheme == Qt::ColorScheme::Unknown) GTEST_SKIP() << "this platform reports no colour scheme";
  ApplyIdentity(*qGuiApp);
  EXPECT_EQ(QGuiApplication::palette().color(QPalette::Window).lightness() < 128, scheme == Qt::ColorScheme::Dark);
  QGuiApplication::setPalette(QPalette());
}

TEST(ColorScheme, ThePortalThemeIsUsedOutsidePlasmaUnlessOneIsChosen) {
  EXPECT_TRUE(WantsPortalTheme("GNOME", false));
  EXPECT_TRUE(WantsPortalTheme("ubuntu:GNOME", false));
  EXPECT_TRUE(WantsPortalTheme("Hyprland", false));
  EXPECT_TRUE(WantsPortalTheme("", false));
  EXPECT_FALSE(WantsPortalTheme("KDE", false));
  EXPECT_FALSE(WantsPortalTheme("GNOME", true));
}

}
}
