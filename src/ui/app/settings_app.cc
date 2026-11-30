// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/settings_app.h"

#include "app/activation.h"

#include <QQuickWindow>

namespace nightcap::ui {

SettingsApp::SettingsApp(Backend* backend) : backend_(backend) {}

bool SettingsApp::Load(const QString& start_page) {
  // launcher.window_opacity and corner_radius show the desktop through the window's backgrounds.
  QQuickWindow::setDefaultAlphaBuffer(true);
  engine_.setInitialProperties(
      {{QStringLiteral("backend"), QVariant::fromValue(backend_)}, {QStringLiteral("startPage"), start_page}});
  engine_.loadFromModule("Nightcap", "Main");
  if (engine_.rootObjects().isEmpty()) return false;
  window_ = qobject_cast<QQuickWindow*>(engine_.rootObjects().constFirst());
  return window_ != nullptr;
}

void SettingsApp::Raise(const QString& activation_token, const QString& page) {
  if (window_ == nullptr) return;
  if (!page.isEmpty()) {
    // Main.qml's show() keeps the unsaved-FFlags guard; "" is the settings page last open.
    const QString view = page == QStringLiteral("home") ? page : QString();
    QMetaObject::invokeMethod(window_, "show", Q_ARG(QString, view));
  }
  if (window_->visibility() == QWindow::Minimized) window_->showNormal();
  PassActivationToken(*window_, activation_token);
  window_->raise();
  window_->requestActivate();
}

}
