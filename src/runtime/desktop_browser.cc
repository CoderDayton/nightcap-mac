// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/desktop_browser.h"

#include <gio/gio.h>

namespace nightcap::runtime {

bool OpenInDesktopBrowser(const std::string& url) {
  if (!g_str_has_prefix(url.c_str(), "https://") && !g_str_has_prefix(url.c_str(), "http://")) return false;
  GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
  if (bus != nullptr) {
    GVariantBuilder options;
    g_variant_builder_init(&options, G_VARIANT_TYPE("a{sv}"));
    GVariant* reply = g_dbus_connection_call_sync(
        bus, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.OpenURI",
        "OpenURI", g_variant_new("(ssa{sv})", "", url.c_str(), &options), nullptr, G_DBUS_CALL_FLAGS_NONE, 5000,
        nullptr, nullptr);
    g_object_unref(bus);
    if (reply != nullptr) {
      g_variant_unref(reply);
      return true;
    }
  }
  return g_app_info_launch_default_for_uri(url.c_str(), nullptr, nullptr) != FALSE;
}

}
