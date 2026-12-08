// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gio/gio.h>

#include <atomic>
#include <cstdio>

#include "nightcap/runtime/env.h"
#include "notification_variant.h"

namespace nightcap::desktop {
namespace {

GVariant* parameters_of(const NotificationCall& call) {
    GVariantBuilder fields;
    g_variant_builder_init(&fields, G_VARIANT_TYPE_VARDICT);
    if (call.portal) {
        g_variant_builder_add(&fields, "{sv}", "title", g_variant_new_string(call.title.c_str()));
        g_variant_builder_add(&fields, "{sv}", "body", g_variant_new_string(call.body.c_str()));
        return g_variant_ref_sink(g_variant_new("(sa{sv})", call.id.c_str(), &fields));
    }
    g_variant_builder_add(&fields, "{sv}", "desktop-entry", g_variant_new_string(call.desktop_entry.c_str()));
    GVariantBuilder actions;
    g_variant_builder_init(&actions, G_VARIANT_TYPE_STRING_ARRAY);
    return g_variant_ref_sink(g_variant_new("(susssasa{sv}i)", call.app_name.c_str(), 0u, call.app_icon.c_str(),
                                            call.title.c_str(), call.body.c_str(), &actions, &fields, -1));
}

std::atomic<std::uint64_t> g_sequence{0};
std::atomic<bool> g_reported{false};

}

std::string PrintNotificationParameters(const NotificationCall& call) {
    GVariant* parameters = parameters_of(call);
    gchar* printed = g_variant_print(parameters, FALSE);
    std::string text = std::string(g_variant_get_type_string(parameters)) + " " + printed;
    g_free(printed);
    g_variant_unref(parameters);
    return text;
}

void ShowDesktopNotification(std::string title, std::string body) {
    const bool sandboxed = runtime::ProcessEnvironment().HasNonEmpty("FLATPAK_ID");
    const NotificationCall call = BuildNotificationCall(sandboxed, title, body, ++g_sequence);
    GError* error = nullptr;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (bus == nullptr) {
        if (!g_reported.exchange(true)) {
            std::fprintf(stderr, "[nightcap] desktop notification failed: %s\n",
                         error != nullptr ? error->message : "no bus");
        }
        g_clear_error(&error);
        return;
    }
    GVariant* parameters = parameters_of(call);
    g_dbus_connection_call(bus, call.bus_name.c_str(), call.object_path.c_str(), call.interface_name.c_str(),
                           call.method.c_str(), parameters, nullptr, G_DBUS_CALL_FLAGS_NONE, -1, nullptr, nullptr,
                           nullptr);
    g_variant_unref(parameters);
    g_object_unref(bus);
}

}
