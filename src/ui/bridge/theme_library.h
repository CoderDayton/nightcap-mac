// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QImage>
#include <QString>

#include <filesystem>
#include <vector>

#include "bridge/theme_file.h"
#include "nightcap/base/result.h"

namespace nightcap::ui {

struct UserTheme {
    // The folder's name.
    QString id;
    std::filesystem::path folder;
    ThemeFile file;

    std::filesystem::path preview() const { return folder / "preview.png"; }
};

// The user's themes, one folder each under `root`. A folder that isn't a theme, or whose theme.json is refused,
// is left alone and not listed.
class ThemeLibrary {
public:
    explicit ThemeLibrary(std::filesystem::path root) : root_(std::move(root)) {}

    const std::filesystem::path& root() const { return root_; }
    // Sorted by name.
    std::vector<UserTheme> List() const;
    // Returns the new theme's id.
    Result<QString> Add(ThemeFile theme, const QImage& preview);
    Result<void> Rename(const QString& id, const QString& name);
    // Gives a saved theme new settings and a new picture; its name and id stay. A null picture keeps the old one.
    Result<void> Replace(const QString& id, ThemeFile theme, const QImage& preview);
    Result<void> Remove(const QString& id);

    static bool IsId(const QString& id);

private:
    QString FreeId(const QString& name) const;

    std::filesystem::path root_;
};

}
