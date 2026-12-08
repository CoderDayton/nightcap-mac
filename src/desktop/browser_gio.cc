// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gio/gio.h>

#include <cstdio>

#include "nightcap/desktop/browser.h"

namespace nightcap::desktop {
namespace {

PortalReply open_with_portal(const std::string& url) {
    GError* error = nullptr;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (bus == nullptr) {
        g_clear_error(&error);
        return PortalReply::kFailed;
    }
    GVariantBuilder options;
    g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
    GVariant* reply = g_dbus_connection_call_sync(
        bus, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.OpenURI",
        "OpenURI", g_variant_new("(ssa{sv})", "", url.c_str(), &options), G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE,
        G_MAXINT, nullptr, &error);
    g_object_unref(bus);
    if (reply != nullptr) {
        g_variant_unref(reply);
        return PortalReply::kOpened;
    }
    const bool timed_out = g_error_matches(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT);
    g_clear_error(&error);
    return timed_out ? PortalReply::kNoAnswer : PortalReply::kFailed;
}

bool open_with_gio(const std::string& url) {
    GError* error = nullptr;
    const gboolean opened = g_app_info_launch_default_for_uri(url.c_str(), nullptr, &error);
    g_clear_error(&error);
    return opened != FALSE;
}

BrowserLauncher& launcher() {
    static auto* shared = new BrowserLauncher(BrowserTransport{
        open_with_portal, open_with_gio,
        [](std::string_view line) { std::fprintf(stderr, "%.*s\n", static_cast<int>(line.size()), line.data()); }});
    return *shared;
}

}

bool OpenInDesktopBrowser(const std::string& url) { return launcher().Open(url); }

}
