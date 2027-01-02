// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <memory>

#include <QGuiApplication>
#include <QPalette>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickStyle>
#include <QStyleHints>
#include <QWindow>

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

TEST(Accent, AStockToolkitBlueBecomesNightcapPurple) {
    for (const QColor stock : {QColor(0x3d, 0xae, 0xe9), QColor(0x30, 0x8c, 0xc6), QColor(0x35, 0x84, 0xe4)}) {
        QPalette palette(kDark);
        palette.setColor(QPalette::Highlight, stock);
        EXPECT_EQ(AccentFor(palette), kNightcapAccent) << stock.name().toStdString();
    }
    EXPECT_EQ(AccentFor(QPalette()), kNightcapAccent) << "Qt's own default highlight";
}

TEST(Accent, AnAccentTheUserPickedIsKept) {
    QPalette palette(kDark);
    palette.setColor(QPalette::Highlight, QColor(0xe9, 0x3d, 0x58));
    EXPECT_EQ(AccentFor(palette), QColor(0xe9, 0x3d, 0x58));
}

TEST(Accent, TheReplacementPaletteKeepsTheAccent) {
    QPalette light(kLight);
    light.setColor(QPalette::Highlight, QColor(0xe9, 0x3d, 0x58));
    const std::optional<QPalette> palette = PaletteFor(Qt::ColorScheme::Dark, light);
    ASSERT_TRUE(palette);
    EXPECT_EQ(palette->color(QPalette::Highlight), QColor(0xe9, 0x3d, 0x58));
    EXPECT_EQ(palette->color(QPalette::Accent), QColor(0xe9, 0x3d, 0x58));
    QPalette breeze(kLight);
    breeze.setColor(QPalette::Highlight, QColor(0x3d, 0xae, 0xe9));
    const std::optional<QPalette> stock = PaletteFor(Qt::ColorScheme::Dark, breeze);
    ASSERT_TRUE(stock);
    EXPECT_EQ(stock->color(QPalette::Highlight), kNightcapAccent);
}

TEST(ColorScheme, TheAppMatchesTheDesktop) {
    const Qt::ColorScheme scheme = QGuiApplication::styleHints()->colorScheme();
    if (scheme == Qt::ColorScheme::Unknown) GTEST_SKIP() << "this platform reports no colour scheme";
    ApplyIdentity(*qGuiApp);
    EXPECT_EQ(QGuiApplication::palette().color(QPalette::Window).lightness() < 128, scheme == Qt::ColorScheme::Dark);
    QGuiApplication::setPalette(QPalette());
}

TEST(OwnColors, NightcapsPaletteIsDarkWithItsPurple) {
    const QPalette palette = NightcapPalette();
    EXPECT_LT(palette.color(QPalette::Window).lightness(), 128);
    EXPECT_GT(palette.color(QPalette::WindowText).lightness(), 128);
    EXPECT_EQ(palette.color(QPalette::Highlight), kNightcapAccent);
    EXPECT_EQ(palette.color(QPalette::Accent), kNightcapAccent);
}

TEST(OwnColors, NightcapsColorsReplaceTheDesktopsUntilTurnedOff) {
    QGuiApplication::setPalette(QPalette());
    const QColor platform = QGuiApplication::palette().color(QPalette::Window);
    UseOwnColors(true);
    EXPECT_EQ(QGuiApplication::palette().color(QPalette::Window), NightcapPalette().color(QPalette::Window));
    EXPECT_EQ(QGuiApplication::palette().color(QPalette::Highlight), kNightcapAccent);
    UseOwnColors(false);
    const Qt::ColorScheme scheme = QGuiApplication::styleHints()->colorScheme();
    const QColor window = QGuiApplication::palette().color(QPalette::Window);
    if (scheme == Qt::ColorScheme::Unknown) {
        EXPECT_EQ(window, platform);
    } else {
        EXPECT_EQ(window.lightness() < 128, scheme == Qt::ColorScheme::Dark);
    }
    QGuiApplication::setPalette(QPalette());
}

TEST(OwnColors, TheDesktopsPaletteIsKnownWhileNightcapsIsShown) {
    QGuiApplication::setPalette(QPalette());
    UseOwnColors(true);
    const QPalette promised = DesktopPalette();
    UseOwnColors(false);
    for (const QPalette::ColorRole role : {QPalette::Window, QPalette::WindowText, QPalette::Highlight}) {
        EXPECT_EQ(promised.color(role), QGuiApplication::palette().color(role)) << role;
    }
    QGuiApplication::setPalette(QPalette());
}

TEST(OwnColors, ADesktopThemeChangeChoosesTheColorsAgain) {
    ApplyIdentity(*qGuiApp);
    UseOwnColors(true);
    // Stands in for colors gone stale after the desktop changed its own.
    QPalette stale = QGuiApplication::palette();
    stale.setColor(QPalette::Highlight, Qt::red);
    QGuiApplication::setPalette(stale);
    QWindow window;
    QEvent change(QEvent::ThemeChange);
    QCoreApplication::sendEvent(&window, &change);
    QCoreApplication::sendEvent(&window, &change);
    QCoreApplication::processEvents();
    EXPECT_EQ(QGuiApplication::palette().color(QPalette::Highlight), kNightcapAccent);
    UseOwnColors(false);
    QGuiApplication::setPalette(QPalette());
}

// Plasma names org.kde.breeze, whose Kirigami plugin reads KDE's color scheme and never Nightcap's palette.
TEST(ControlsStyle, TheLauncherKeepsItsOwnStyleOverTheDesktops) {
    QQuickStyle::setStyle(QStringLiteral("org.kde.breeze"));
    ChooseControlsStyle();
    EXPECT_EQ(QQuickStyle::name(), QStringLiteral("Fusion"));
}

// A desktop can export a style the AppImage doesn't carry, and then no window loads.
TEST(ControlsStyle, AStyleNamedByTheEnvironmentDoesNotStopControlsLoading) {
    qputenv("QT_QUICK_CONTROLS_STYLE", "org.example.missing");
    ChooseControlsStyle();
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData("import QtQuick.Controls\nButton {}", QUrl());
    const std::unique_ptr<QObject> button(component.create());
    EXPECT_NE(button, nullptr) << component.errorString().toStdString();
    qunsetenv("QT_QUICK_CONTROLS_STYLE");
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
