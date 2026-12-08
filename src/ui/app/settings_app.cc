// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/settings_app.h"

#include "app/activation.h"
#include "app/identity.h"
#include "bridge/backend.h"
#include "bridge/config_controller.h"
#include "bridge/setting_item.h"

#include <QQuickWindow>

namespace nightcap::ui {

SettingsApp::SettingsApp(Backend* backend) : backend_(backend) {}

bool SettingsApp::Load(const QString& start_page) {
    // Before the window, so its first frame already has the right colors.
    const SettingItem* colors = backend_->config()->item(QStringLiteral("launcher.desktop_colors"));
    if (colors != nullptr) UseOwnColors(!colors->value().toBool());
    // launcher.window_opacity and corner_radius show the desktop through the window's backgrounds.
    QQuickWindow::setDefaultAlphaBuffer(true);
    engine_.setInitialProperties(
        {{QStringLiteral("backend"), QVariant::fromValue(backend_)}, {QStringLiteral("startPage"), start_page}});
    engine_.loadFromModule("Nightcap", "Main");
    if (engine_.rootObjects().isEmpty()) return false;
    window_ = qobject_cast<QQuickWindow*>(engine_.rootObjects().constFirst());
    if (window_ == nullptr) return false;
    if (colors != nullptr) {
        QObject::connect(colors, &SettingItem::valueChanged, window_,
                         [colors] { UseOwnColors(!colors->value().toBool()); });
    }
    return true;
}

void SettingsApp::Raise(const QString& activation_token, const QString& page) {
    if (window_ == nullptr) return;
    if (!page.isEmpty()) {
        // Main.qml's show() keeps the unsaved-FFlags guard; "" is the settings page last open.
        const QString view = page == QStringLiteral("home") ? page : QString();
        QMetaObject::invokeMethod(window_, "show", Q_ARG(QString, view));
    }
    if (!window_->isVisible()) window_->show();
    if (window_->visibility() == QWindow::Minimized) window_->showNormal();
    PassActivationToken(*window_, activation_token);
    window_->raise();
    window_->requestActivate();
}

}
