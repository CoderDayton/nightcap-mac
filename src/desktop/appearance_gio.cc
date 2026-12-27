// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gio/gio.h>

#include "nightcap/desktop/appearance.h"

namespace nightcap::desktop {
namespace {

constexpr int kPortalTimeoutMs = 1000;

GVariant* call_settings(GDBusConnection* bus, const char* method, const char* group, const char* key) {
    GError* error = nullptr;
    GVariant* reply =
        g_dbus_connection_call_sync(bus, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                    "org.freedesktop.portal.Settings", method, g_variant_new("(ss)", group, key),
                                    G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, kPortalTimeoutMs, nullptr, &error);
    g_clear_error(&error);
    return reply;
}

// Null when the desktop doesn't tell; the caller frees it.
GVariant* read_setting(const char* group, const char* key) {
    GError* error = nullptr;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (bus == nullptr) {
        g_clear_error(&error);
        return nullptr;
    }
    GVariant* reply = call_settings(bus, "ReadOne", group, key);
    if (reply == nullptr) reply = call_settings(bus, "Read", group, key);
    g_object_unref(bus);
    if (reply == nullptr) return nullptr;
    GVariant* value = nullptr;
    g_variant_get(reply, "(v)", &value);
    g_variant_unref(reply);
    while (value != nullptr && g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
        GVariant* inner = g_variant_get_variant(value);
        g_variant_unref(value);
        value = inner;
    }
    return value;
}

}

std::optional<ColorScheme> ReadDesktopColorScheme() {
    GVariant* const value = read_setting("org.freedesktop.appearance", "color-scheme");
    std::optional<ColorScheme> scheme;
    if (value != nullptr && g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32)) {
        scheme = ColorSchemeFromPortal(g_variant_get_uint32(value));
    }
    if (value != nullptr) g_variant_unref(value);
    return scheme;
}

CursorTheme ReadDesktopCursorTheme() {
    constexpr const char* kGroup = "org.gnome.desktop.interface";
    CursorTheme theme;
    if (GVariant* const name = read_setting(kGroup, "cursor-theme")) {
        if (g_variant_is_of_type(name, G_VARIANT_TYPE_STRING)) theme.name = g_variant_get_string(name, nullptr);
        g_variant_unref(name);
    }
    if (GVariant* const size = read_setting(kGroup, "cursor-size")) {
        if (g_variant_is_of_type(size, G_VARIANT_TYPE_INT32)) theme.size = g_variant_get_int32(size);
        g_variant_unref(size);
    }
    return theme;
}

}
