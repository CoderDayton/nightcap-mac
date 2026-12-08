// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/desktop/notification.h"

#include <unistd.h>

namespace nightcap::desktop {

NotificationCall BuildNotificationCall(bool sandboxed, std::string_view title, std::string_view body,
                                       std::uint64_t sequence) {
    NotificationCall call;
    call.title = title;
    call.body = body;
    if (sandboxed) {
        call.bus_name = "org.freedesktop.portal.Desktop";
        call.object_path = "/org/freedesktop/portal/desktop";
        call.interface_name = "org.freedesktop.portal.Notification";
        call.method = "AddNotification";
        call.portal = true;
        call.id = "nightcap-" + std::to_string(::getpid()) + "-" + std::to_string(sequence);
        return call;
    }
    call.bus_name = "org.freedesktop.Notifications";
    call.object_path = "/org/freedesktop/Notifications";
    call.interface_name = "org.freedesktop.Notifications";
    call.method = "Notify";
    call.app_name = "Nightcap";
    call.app_icon = kDesktopEntry;
    call.desktop_entry = kDesktopEntry;
    return call;
}

}
