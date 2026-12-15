// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QString>

#include <map>
#include <string>
#include <string_view>

#include "nightcap/base/result.h"

namespace nightcap::ui {

// The settings a theme holds, under launcher. Applying a theme sets each one; a key the theme leaves out goes
// back to its default.
inline constexpr std::string_view kThemeKeys[] = {
    "desktop_colors", "accent",          "background",     "background_scene", "background_file", "background_fit",
    "background_dim", "background_blur", "window_opacity", "blur_desktop",     "corner_radius",
};

inline constexpr int kThemeFormat = 1;
inline constexpr qsizetype kMaximumThemeJson = 16 * 1024;
inline constexpr qsizetype kMaximumThemeName = 48;

// A theme folder's theme.json: a name and setting values, spelled as config.yaml spells them.
struct ThemeFile {
    QString name;
    std::map<std::string, std::string, std::less<>> values;
};

// Refuses anything config.yaml would refuse for the same key, and names the first problem found.
Result<ThemeFile> ParseThemeFile(const QByteArray& json);
QByteArray WriteThemeFile(const ThemeFile& theme);

QString CleanThemeName(const QString& name);

}
