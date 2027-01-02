// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/after_play.h"

#include <QQuickWindow>

#include "app/settings_app.h"
#include "app/tray.h"
#include "bridge/backend.h"

namespace nightcap::ui {

AfterPlay::AfterPlay(Backend* backend, SettingsApp* app, Tray* tray, QObject* parent)
    : QObject(parent), backend_(backend), app_(app), tray_(tray) {
    connect(backend_, &Backend::gameShown, this, &AfterPlay::OnGameShown);
    connect(backend_, &Backend::gameEnded, this, [this] { app_->Raise(); });
}

void AfterPlay::OnGameShown(const QString& action) {
    QQuickWindow* window = app_->window();
    if (window == nullptr) return;
    if (action == QLatin1String("close")) {
        // Through Main.qml's onClosing, so unsaved flags and a running update still ask first.
        window->close();
    } else if (action == QLatin1String("minimize")) {
        if (tray_->Show()) {
            window->hide();
        } else {
            window->showMinimized();
        }
    }
}

}
