// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QMenu>
#include <QObject>

#include <functional>

class QAction;
class QSystemTrayIcon;

namespace nightcap::ui {

class Backend;
class SettingsApp;

// The launcher's one icon in the system tray, there for as long as the launcher is.
class Tray : public QObject {
    Q_OBJECT

public:
    Tray(Backend* backend, SettingsApp* app, QObject* parent = nullptr);
    ~Tray() override;

    // False, with nothing shown, when the desktop has no tray.
    bool Show();
    QMenu& menu() { return menu_; }
    // Takes the place of asking the desktop for a tray.
    void set_available(std::function<bool()> available) { available_ = std::move(available); }
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void Sync();
    void CopyLink();
    void CloseLauncher();
    bool KeepsLauncher() const;

    Backend* backend_;
    SettingsApp* app_;
    std::function<bool()> available_;
    QMenu menu_;
    QSystemTrayIcon* icon_ = nullptr;
    QAction* location_ = nullptr;
    QAction* copy_ = nullptr;
    QAction* rejoin_ = nullptr;
    QAction* close_game_ = nullptr;
};

}
