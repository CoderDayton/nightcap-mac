// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QColor>
#include <QImage>
#include <QObject>
#include <QQuickWindow>
#include <QString>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "bridge/theme_library.h"
#include "nightcap/settings/schema.h"

namespace nightcap::ui {

class ConfigController;

// Themes are saved sets of the launcher's look settings. Choosing one writes its values to config.yaml as one
// change, so undo takes it back, and after that they are ordinary settings. Nightcap and Desktop are built in;
// the user's own live one folder each in `themes_root`. The current theme is whichever one the settings match.
class ThemeController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(QVariantList themes READ themes NOTIFY changed)
    Q_PROPERTY(QString current READ current NOTIFY changed)
    // launcher.accent as "#rrggbb", or empty while the palette's own is used.
    Q_PROPERTY(QString accent READ accent NOTIFY changed)
    Q_PROPERTY(QColor themeAccent READ themeAccent NOTIFY changed)
    Q_PROPERTY(QVariantList accents READ accents CONSTANT)
    // Why the last save, rename or delete failed; empty after one succeeds.
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)

public:
    // `accent`, "#rrggbb", is shown over the file's until an accent or theme is picked.
    ThemeController(ConfigController* config, QString accent, std::filesystem::path themes_root,
                    QObject* parent = nullptr);

    QVariantList themes() const;
    QString current() const { return current_; }
    QString accent() const { return accent_; }
    QColor themeAccent() const;
    QVariantList accents() const;
    QString problem() const { return problem_; }

    Q_INVOKABLE bool choose(const QString& id);
    // "#rrggbb" in either case, or empty for the palette's own. Anything else is refused.
    Q_INVOKABLE bool chooseAccent(const QString& color);
    Q_INVOKABLE QString saveAs(const QString& name, const QImage& preview);
    // Puts the current look into a saved theme, under the name it has.
    Q_INVOKABLE bool update(const QString& id, const QImage& preview);
    Q_INVOKABLE bool rename(const QString& id, const QString& name);
    Q_INVOKABLE bool remove(const QString& id);
    Q_INVOKABLE void dismissProblem() { SetProblem(QString()); }
    // QML's grabToImage can't take a whole ApplicationWindow: its root item isn't QML's.
    Q_INVOKABLE QImage captureWindow(QQuickWindow* window) const {
        return window != nullptr ? window->grabWindow() : QImage();
    }

    // Gives the application the launcher's colors now and whenever they change. Only the launcher window asks
    // for this; headless users of the backend leave the application's palette alone.
    void FollowWithColors();
    // Studio's side has the blue in place of the violet while no accent is picked.
    void SetStudio(bool studio);

signals:
    void changed();
    void problemChanged();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // Full keys to values; a look key left out goes back to its default, launcher.background_file aside.
    using Values = std::map<std::string, settings::Value, std::less<>>;
    struct Preset {
        QString id;
        Values values;
    };

    std::vector<Preset> Presets() const;
    // The look on screen as a theme without a name; nothing, with the problem said, when it can't be saved.
    std::optional<ThemeFile> CurrentLook();
    bool Matches(const Values& values) const;
    void Reload();
    void Refresh();
    void ApplyColors() const;
    // Returns whether `problem` is empty, so failures read as `return SetProblem(why);`.
    bool SetProblem(const QString& problem);

    ConfigController* config_;
    ThemeLibrary library_;
    std::vector<UserTheme> user_;
    QString accent_override_;
    QString current_;
    QString accent_;
    bool own_colors_ = true;
    QString problem_;
    bool colors_ = false;
    bool studio_ = false;
};

}
