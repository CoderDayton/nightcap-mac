// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QPalette>
#include <Qt>

#include <optional>
#include <string_view>

class QElapsedTimer;
class QGuiApplication;
class QObject;

namespace nightcap::ui {

// The software renderer keeps the launcher light; `gpu` leaves Qt's own pick, which shaders need, if it starts.
// False when the GPU was wanted and didn't start. With `gpu`, call it after the QGuiApplication and before any window.
bool ChooseRenderer(bool gpu = false);
void ChooseControlsStyle();
void ChoosePlatformTheme();
void ApplyIdentity(QGuiApplication& application);
void ReportFirstFrame(QObject* root, const QElapsedTimer& started);

// Nightcap's violet, also used while the desktop leaves the accent at a toolkit's stock blue.
inline constexpr QColor kNightcapAccent(0x5b, 0x4a, 0x9c);
// The same violet turned to the Studio tile's blue: its OKLCH lightness and chroma, hue 266°.
inline constexpr QColor kStudioAccent(0x3a, 0x54, 0xa1);

// Nightcap's dark palette and purple, unless the launcher's theme asks for the desktop's.
QPalette NightcapPalette();
void UseOwnColors(bool on);
// The user's accent over the theme's, in either theme; an invalid color gives the theme's back.
void UseAccent(const QColor& accent);
// Light or dark text, whichever reads better on `accent`.
QColor InkOn(const QColor& accent);
// The palette the desktop's colors give the launcher, also while Nightcap's own are in use.
QPalette DesktopPalette();

QColor AccentFor(const QPalette& system);
bool WantsPortalTheme(std::string_view desktop, bool theme_chosen);
QPalette BreezePalette(bool dark);
std::optional<QPalette> PaletteFor(Qt::ColorScheme scheme, const QPalette& current);

}
