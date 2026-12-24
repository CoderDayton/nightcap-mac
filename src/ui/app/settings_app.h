// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QQmlApplicationEngine>
#include <QQuickWindow>

#include "bridge/backend.h"

namespace nightcap::ui {

class SettingsApp {
public:
    explicit SettingsApp(Backend* backend);

    // start_page: "home" or "settings", Main.qml's startPage.
    bool Load(const QString& start_page);
    QQuickWindow* window() const { return window_; }
    QQmlApplicationEngine& engine() { return engine_; }
    // `page` "home" shows Home, "servers" Servers, "settings" the settings pages; empty leaves the view as it is.
    void Raise(const QString& activation_token = QString(), const QString& page = QString());

private:
    Backend* backend_;
    QQmlApplicationEngine engine_;
    QQuickWindow* window_ = nullptr;
};

}
