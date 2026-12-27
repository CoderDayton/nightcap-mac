// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "helper/surface.h"

#include <cstdio>

#include "helper/bridge.h"
#include "helper/panel_input.h"
#include "helper/policy.h"
#include "helper/session.h"

namespace nightcap::webview {
namespace {

WebKitSettings* make_settings(const Context& context) {
    WebKitSettings* settings = webkit_settings_new();
    webkit_settings_set_enable_javascript(settings, TRUE);
    webkit_settings_set_enable_page_cache(settings, TRUE);
    webkit_settings_set_javascript_can_open_windows_automatically(settings, TRUE);
    // As WKWebView: the engine's own user agent, then the client's applicationNameForUserAgent.
    // WebKit keeps its old user agent when it refuses one, so check it took ours.
    const std::string& name = context.start.application_name;
    const std::string cleaned = user_agent_name(name);
    if (cleaned != name)
        std::fprintf(stderr, "[webview] user agent app name \"%s\" sent as \"%s\"\n", name.c_str(), cleaned.c_str());
    bool applied = false;
    if (!cleaned.empty()) {
        const std::string agent = std::string(webkit_settings_get_user_agent(settings)) + " " + cleaned;
        webkit_settings_set_user_agent(settings, agent.c_str());
        applied = agent == webkit_settings_get_user_agent(settings);
        if (!applied)
            std::fprintf(stderr, "[webview] WebKit refused the user agent app name \"%s\"\n", cleaned.c_str());
    }
    if (!applied) webkit_settings_set_user_agent_with_application_details(settings, "Roblox", "Darwin");
    if (context.environment.software_compositing) {
        webkit_settings_set_hardware_acceleration_policy(settings, WEBKIT_HARDWARE_ACCELERATION_POLICY_NEVER);
    }
    if (context.environment.trace) {
        webkit_settings_set_enable_developer_extras(settings, TRUE);
        webkit_settings_set_enable_write_console_messages_to_stdout(settings, TRUE);
    }
    return settings;
}

gboolean on_key(GtkEventControllerKey*, guint key, guint, GdkModifierType state, gpointer data) {
    const bool control = (state & GDK_CONTROL_MASK) != 0;
    if (key == GDK_KEY_F5 || (control && (key == GDK_KEY_r || key == GDK_KEY_R))) {
        reload_page(*static_cast<Surface*>(data));
        return TRUE;
    }
    return FALSE;
}

void on_reload_clicked(GtkButton*, gpointer data) { reload_page(*static_cast<Surface*>(data)); }

void on_view_close(WebKitWebView*, gpointer data) {
    auto* surface = static_cast<Surface*>(data);
    if (surface->primary) {
        surface->context->terminate("primary WebView requested close");
    } else if (surface->window != nullptr) {
        gtk_window_destroy(surface->window);
    }
}

gboolean on_close_request(GtkWindow*, gpointer data) {
    auto* surface = static_cast<Surface*>(data);
    if (!surface->primary) return FALSE;
    surface->context->terminate("primary WebView window closed");
    return TRUE;
}

void on_destroy(GtkWidget*, gpointer data) {
    auto* surface = static_cast<Surface*>(data);
    cancel_retry(*surface);
    surface->window = nullptr;
    surface->view = nullptr;
    surface->banner = nullptr;
}

void on_map(GtkWidget*, gpointer) { std::fputs("[webview] window mapped\n", stderr); }
void on_unmap(GtkWidget*, gpointer) { std::fputs("[webview] window unmapped\n", stderr); }

GtkWidget* on_create(WebKitWebView* view, WebKitNavigationAction*, gpointer data) {
    auto* parent = static_cast<Surface*>(data);
    if (parent->context->terminating) return nullptr;
    Surface* popup = create_surface(*parent->context, view, parent);
    return popup != nullptr ? GTK_WIDGET(popup->view) : nullptr;
}

void on_ready_to_show(WebKitWebView*, gpointer data) {
    auto* surface = static_cast<Surface*>(data);
    if (surface->window != nullptr) gtk_window_present(surface->window);
}

GtkWidget* make_banner(Surface& surface) {
    GtkWidget* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_margin_start(row, 12);
    gtk_widget_set_margin_end(row, 12);
    gtk_widget_set_margin_top(row, 8);
    gtk_widget_set_margin_bottom(row, 8);
    GtkWidget* label = gtk_label_new("Couldn't load the page. Check your connection and try again.");
    gtk_label_set_wrap(GTK_LABEL(label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_widget_set_hexpand(label, TRUE);
    GtkWidget* retry = gtk_button_new_with_label("Retry");
    g_signal_connect(retry, "clicked", G_CALLBACK(on_reload_clicked), &surface);
    gtk_box_append(GTK_BOX(row), label);
    gtk_box_append(GTK_BOX(row), retry);
    GtkWidget* revealer = gtk_revealer_new();
    gtk_revealer_set_child(GTK_REVEALER(revealer), row);
    gtk_revealer_set_reveal_child(GTK_REVEALER(revealer), FALSE);
    surface.banner = GTK_REVEALER(revealer);
    return revealer;
}

GtkWidget* make_header(Surface& surface) {
    GtkWidget* header = gtk_header_bar_new();
    GtkWidget* reload = gtk_button_new_from_icon_name("view-refresh-symbolic");
    gtk_widget_set_tooltip_text(reload, "Reload page (Ctrl+R or F5)");
    gtk_accessible_update_property(GTK_ACCESSIBLE(reload), GTK_ACCESSIBLE_PROPERTY_LABEL, "Reload page", -1);
    g_signal_connect(reload, "clicked", G_CALLBACK(on_reload_clicked), &surface);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), reload);
    return header;
}

WebKitWebView* make_view(Context& context, Surface& surface, WebKitWebView* related) {
    WebKitUserContentManager* content = webkit_user_content_manager_new();
    if (!connect_bridge(surface, content)) {
        std::fputs("[webview] failed to register the RobloxWKHybrid handler\n", stderr);
        g_object_unref(content);
        return nullptr;
    }
    WebKitSettings* settings = make_settings(context);
    WebKitWebsitePolicies* policies = webkit_website_policies_new_with_policies(
        "autoplay", context.start.autoplay ? WEBKIT_AUTOPLAY_ALLOW : WEBKIT_AUTOPLAY_ALLOW_WITHOUT_SOUND, nullptr);
    GObject* object =
        related != nullptr
            ? G_OBJECT(g_object_new(WEBKIT_TYPE_WEB_VIEW, "related-view", related, "user-content-manager", content,
                                    "settings", settings, "website-policies", policies, nullptr))
            : G_OBJECT(g_object_new(WEBKIT_TYPE_WEB_VIEW, "network-session", context.session, "user-content-manager",
                                    content, "settings", settings, "website-policies", policies, nullptr));
    g_object_unref(policies);
    g_object_unref(settings);
    g_object_unref(content);
    WebKitWebView* view = WEBKIT_WEB_VIEW(object);
    if (view == nullptr || webkit_web_view_get_network_session(view) != context.session) {
        std::fputs("[webview] failed to create a shared-session WebView\n", stderr);
        if (view != nullptr) g_object_ref_sink(view), g_object_unref(view);
        return nullptr;
    }
    return view;
}

}

Surface* create_surface(Context& context, WebKitWebView* related, Surface* parent) {
    auto owned = std::make_unique<Surface>();
    Surface& surface = *owned;
    surface.context = &context;
    surface.primary = parent == nullptr;
    surface.view = make_view(context, surface, related);
    if (surface.view == nullptr) return nullptr;
    if (context.start.panel) use_panel_input(surface.view);
    GtkWidget* window = gtk_application_window_new(context.application);
    surface.window = GTK_WINDOW(window);
    gtk_window_set_title(surface.window, "Roblox");
    gtk_window_set_default_size(surface.window, surface.primary ? 1100 : 900, surface.primary ? 760 : 720);
    if (parent != nullptr && parent->window != nullptr) gtk_window_set_transient_for(surface.window, parent->window);
    if (context.start.panel && surface.primary) {
        gtk_window_set_decorated(surface.window, FALSE);
    } else {
        gtk_window_set_titlebar(surface.window, make_header(surface));
    }
    GtkWidget* content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(content), make_banner(surface));
    gtk_widget_set_vexpand(GTK_WIDGET(surface.view), TRUE);
    gtk_box_append(GTK_BOX(content), GTK_WIDGET(surface.view));
    gtk_window_set_child(surface.window, content);
    GtkEventController* keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_key), &surface);
    gtk_widget_add_controller(window, keys);
    g_signal_connect(window, "close-request", G_CALLBACK(on_close_request), &surface);
    g_signal_connect(window, "destroy", G_CALLBACK(on_destroy), &surface);
    g_signal_connect(window, "map", G_CALLBACK(on_map), &surface);
    g_signal_connect(window, "unmap", G_CALLBACK(on_unmap), &surface);
    g_signal_connect(surface.view, "close", G_CALLBACK(on_view_close), &surface);
    g_signal_connect(surface.view, "create", G_CALLBACK(on_create), &surface);
    g_signal_connect(surface.view, "ready-to-show", G_CALLBACK(on_ready_to_show), &surface);
    g_signal_connect(surface.view, "authenticate", G_CALLBACK(on_authenticate), &context);
    connect_policy(surface);
    context.surfaces.push_back(std::move(owned));
    return &surface;
}

void set_banner(Surface& surface, bool shown) {
    if (surface.banner != nullptr) gtk_revealer_set_reveal_child(surface.banner, shown);
}

void cancel_retry(Surface& surface) {
    if (surface.retry_timer != 0) g_source_remove(surface.retry_timer);
    surface.retry_timer = 0;
}

void reload_page(Surface& surface) {
    surface.retried = false;
    cancel_retry(surface);
    std::fputs("[webview] page reload requested\n", stderr);
    if (surface.view != nullptr && webkit_web_view_get_uri(surface.view) != nullptr) {
        webkit_web_view_reload_bypass_cache(surface.view);
    }
}

}
