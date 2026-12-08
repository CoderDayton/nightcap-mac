// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gio/gio.h>

#include "nightcap/desktop/appearance.h"

namespace nightcap::desktop {
namespace {

constexpr int kPortalTimeoutMs = 1000;

GVariant* read_setting(GDBusConnection* bus, const char* method) {
    GError* error = nullptr;
    GVariant* reply = g_dbus_connection_call_sync(
        bus, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings",
        method, g_variant_new("(ss)", "org.freedesktop.appearance", "color-scheme"), G_VARIANT_TYPE("(v)"),
        G_DBUS_CALL_FLAGS_NONE, kPortalTimeoutMs, nullptr, &error);
    g_clear_error(&error);
    return reply;
}

}

std::optional<ColorScheme> ReadDesktopColorScheme() {
    GError* error = nullptr;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (bus == nullptr) {
        g_clear_error(&error);
        return std::nullopt;
    }
    GVariant* reply = read_setting(bus, "ReadOne");
    if (reply == nullptr) reply = read_setting(bus, "Read");
    g_object_unref(bus);
    if (reply == nullptr) return std::nullopt;
    GVariant* value = nullptr;
    g_variant_get(reply, "(v)", &value);
    g_variant_unref(reply);
    while (value != nullptr && g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
        GVariant* inner = g_variant_get_variant(value);
        g_variant_unref(value);
        value = inner;
    }
    std::optional<ColorScheme> scheme;
    if (value != nullptr && g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32)) {
        scheme = ColorSchemeFromPortal(g_variant_get_uint32(value));
    }
    if (value != nullptr) g_variant_unref(value);
    return scheme;
}

}
