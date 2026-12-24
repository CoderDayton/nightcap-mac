// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>

#include <memory>

class QAction;
class QMenu;
class QSystemTrayIcon;

namespace nightcap::ui {

class Backend;
class SettingsApp;

// Carries out launcher.after_play once the game shows, and brings the window back.
class AfterPlay : public QObject {
    Q_OBJECT

public:
    AfterPlay(Backend* backend, SettingsApp* app, QObject* parent = nullptr);
    ~AfterPlay() override;

private:
    void OnGameShown(const QString& action);
    void HideToTray();
    void SyncMenu();
    void CopyLastLink();

    Backend* backend_;
    SettingsApp* app_;
    std::unique_ptr<QMenu> menu_;
    QSystemTrayIcon* tray_ = nullptr;
    QAction* rejoin_ = nullptr;
    QAction* copy_ = nullptr;
    QAction* stop_ = nullptr;
};

}
