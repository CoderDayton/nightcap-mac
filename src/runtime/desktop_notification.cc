// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/desktop_notification.h"

#include <gio/gio.h>

#include <cstdio>
#include <cstdlib>

namespace nightcap::runtime {

DesktopNotificationCall BuildDesktopNotificationCall(bool sandboxed, std::string_view title, std::string_view body) {
  const std::string owned_title(title);
  const std::string owned_body(body);
  DesktopNotificationCall call;
  if (sandboxed) {
    call.bus_name = "org.freedesktop.portal.Desktop";
    call.object_path = "/org/freedesktop/portal/desktop";
    call.interface_name = "org.freedesktop.portal.Notification";
    call.method = "AddNotification";
    GVariantBuilder fields;
    g_variant_builder_init(&fields, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&fields, "{sv}", "title", g_variant_new_string(owned_title.c_str()));
    g_variant_builder_add(&fields, "{sv}", "body", g_variant_new_string(owned_body.c_str()));
    call.parameters = g_variant_ref_sink(g_variant_new("(sa{sv})", "nightcap", &fields));
    return call;
  }
  call.bus_name = "org.freedesktop.Notifications";
  call.object_path = "/org/freedesktop/Notifications";
  call.interface_name = "org.freedesktop.Notifications";
  call.method = "Notify";
  call.parameters =
      g_variant_ref_sink(g_variant_new("(susssasa{sv}i)", "Nightcap", 0u, "io.github.CoderDayton.nightcap-next",
                                       owned_title.c_str(), owned_body.c_str(), nullptr, nullptr, -1));
  return call;
}

void ShowDesktopNotification(std::string title, std::string body) {
  DesktopNotificationCall call = BuildDesktopNotificationCall(std::getenv("FLATPAK_ID") != nullptr, title, body);
  GError* error = nullptr;
  GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
  if (bus != nullptr) {
    g_dbus_connection_call(bus, call.bus_name.c_str(), call.object_path.c_str(), call.interface_name.c_str(),
                           call.method.c_str(), call.parameters, nullptr, G_DBUS_CALL_FLAGS_NONE, -1, nullptr,
                           nullptr, nullptr);
    g_object_unref(bus);
  } else {
    std::fprintf(stderr, "[nightcap] desktop notification failed: %s\n", error != nullptr ? error->message : "no bus");
    g_clear_error(&error);
  }
  g_variant_unref(call.parameters);
}

}
