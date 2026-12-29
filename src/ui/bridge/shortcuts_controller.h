// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <filesystem>
#include <functional>

#include "nightcap/desktop/game_shortcut.h"

namespace nightcap::ui {

// Games on the desktop and in the app menu. `place` is a place id as the server list gives it.
class ShortcutsController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(bool appMenu READ appMenu CONSTANT)
    // False without a desktop folder.
    Q_PROPERTY(bool desktop READ desktop CONSTANT)

public:
    // `written` gets the app menu's folder after each change to it.
    ShortcutsController(desktop::GameShortcutPlaces places, std::function<void(const std::filesystem::path&)> written,
                        QObject* parent = nullptr);

    bool appMenu() const { return !places_.applications.empty(); }
    bool desktop() const { return !places_.desktop.empty(); }

    void refresh();
    Q_INVOKABLE bool inAppMenu(const QString& place) const;
    Q_INVOKABLE bool onDesktop(const QString& place) const;
    // Adds the game, or removes it when it is there. `thumbnail` is the icon's file URL, or empty.
    Q_INVOKABLE void toggleAppMenu(const QString& place, const QString& name, const QString& thumbnail);
    Q_INVOKABLE void toggleDesktop(const QString& place, const QString& name, const QString& thumbnail);

signals:
    void said(const QString& status);

private:
    bool Toggle(const std::filesystem::path& folder, const QString& place, const QString& name,
                const QString& thumbnail, const QString& added, const QString& removed);

    desktop::GameShortcutPlaces places_;
    std::function<void(const std::filesystem::path&)> written_;
};

}
