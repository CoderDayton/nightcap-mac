// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/window_menu.h"

#include <QWindow>

#ifdef NIGHTCAP_UI_WAYLAND_TOKEN
#include <QtWaylandClient/private/qwaylanddisplay_p.h>
#include <QtWaylandClient/private/qwaylandshellsurface_p.h>
#include <QtWaylandClient/private/qwaylandwindow_p.h>
#endif

namespace nightcap::ui {

bool ShowWindowMenu(QWindow& window) {
#ifdef NIGHTCAP_UI_WAYLAND_TOKEN
    auto* wayland = dynamic_cast<QtWaylandClient::QWaylandWindow*>(window.handle());
    if (wayland == nullptr || wayland->shellSurface() == nullptr) return false;
    QtWaylandClient::QWaylandInputDevice* seat = wayland->display()->lastInputDevice();
    if (seat == nullptr) seat = wayland->display()->defaultInputDevice();
    return seat != nullptr && wayland->shellSurface()->showWindowMenu(seat);
#else
    (void)window;
    return false;
#endif
}

}
