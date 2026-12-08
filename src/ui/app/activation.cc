// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/activation.h"

#include <QGuiApplication>
#include <QWindow>

#ifdef NIGHTCAP_UI_WAYLAND_TOKEN
#include <QtWaylandClient/private/qwaylandwindow_p.h>
#endif

namespace nightcap::ui {

void PassActivationToken(QWindow& window, const QString& token) {
    if (token.isEmpty() || !QGuiApplication::platformName().startsWith(QLatin1String("wayland"))) return;
#ifdef NIGHTCAP_UI_WAYLAND_TOKEN
    if (auto* wayland = dynamic_cast<QtWaylandClient::QWaylandWindow*>(window.handle())) {
        wayland->setXdgActivationToken(token);
        return;
    }
#else
    (void)window;
#endif
    qputenv("XDG_ACTIVATION_TOKEN", token.toUtf8());
}

}
