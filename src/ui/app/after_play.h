// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>

namespace nightcap::ui {

class Backend;
class SettingsApp;
class Tray;

// Carries out launcher.after_play once the game shows, and brings the window back.
class AfterPlay : public QObject {
    Q_OBJECT

public:
    AfterPlay(Backend* backend, SettingsApp* app, Tray* tray, QObject* parent = nullptr);

private:
    void OnGameShown(const QString& action);

    Backend* backend_;
    SettingsApp* app_;
    Tray* tray_;
};

}
