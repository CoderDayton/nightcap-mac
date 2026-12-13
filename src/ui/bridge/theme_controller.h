// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

namespace nightcap::ui {

class ConfigController;

// The launcher's theme. launcher.theme names it; while that is empty, launcher.desktop_colors from before
// themes picks Desktop. A theme gives the launcher its colors and the starting values of its look settings,
// which the user's own changes on Appearance stay on top of.
class ThemeController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    // Each theme as {id, name, by, window, card, accent, text}: the last four draw its tile.
    Q_PROPERTY(QVariantList themes READ themes NOTIFY changed)
    Q_PROPERTY(QString current READ current NOTIFY changed)

public:
    // `override` names a theme shown over the file's until one is picked; empty or unknown leaves the file's.
    ThemeController(ConfigController* config, QString override, QObject* parent = nullptr);

    QVariantList themes() const;
    QString current() const { return current_; }

    Q_INVOKABLE bool choose(const QString& id);

    // Gives the application the current theme's colors now and whenever the theme changes. Only the launcher
    // window asks for this; headless users of the backend leave the application's palette alone.
    void FollowWithColors();

signals:
    void changed();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void Resolve();

    ConfigController* config_;
    QString override_;
    QString current_;
    bool colors_ = false;
};

}
