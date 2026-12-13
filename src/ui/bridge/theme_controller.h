// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QColor>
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
    // launcher.accent as "#rrggbb", or empty while the theme's own is used.
    Q_PROPERTY(QString accent READ accent NOTIFY changed)
    Q_PROPERTY(QColor themeAccent READ themeAccent NOTIFY changed)
    // The swatches offered beside the theme's own and a picked color, each as {name, color}.
    Q_PROPERTY(QVariantList accents READ accents CONSTANT)

public:
    // `theme` names a theme shown over the file's until one is picked; empty or unknown leaves the file's.
    // `accent`, "#rrggbb", does the same for the accent until one is picked.
    ThemeController(ConfigController* config, QString theme, QString accent, QObject* parent = nullptr);

    QVariantList themes() const;
    QString current() const { return current_; }
    QString accent() const { return accent_; }
    QColor themeAccent() const;
    QVariantList accents() const;

    Q_INVOKABLE bool choose(const QString& id);
    // "#rrggbb" in either case, or empty for the theme's own. Anything else is refused.
    Q_INVOKABLE bool chooseAccent(const QString& color);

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
    QString accent_override_;
    QString current_;
    QString accent_;
    bool colors_ = false;
};

}
