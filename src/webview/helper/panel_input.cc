// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "helper/panel_input.h"

#include <algorithm>

namespace {

struct PanelInput {
    WebKitInputMethodContext parent;
    GtkIMContext* keys;
    GtkIMContext* method;
    GtkIMContext* composing;  // Whichever of the two last had unfinished text.
};
struct PanelInputClass {
    WebKitInputMethodContextClass parent;
};

GObjectClass* g_parent = nullptr;

PanelInput* self_of(gpointer object) { return reinterpret_cast<PanelInput*>(object); }

void on_start(GtkIMContext* from, gpointer object) {
    self_of(object)->composing = from;
    g_signal_emit_by_name(object, "preedit-started");
}
void on_changed(GtkIMContext* from, gpointer object) {
    self_of(object)->composing = from;
    g_signal_emit_by_name(object, "preedit-changed");
}
void on_end(GtkIMContext*, gpointer object) { g_signal_emit_by_name(object, "preedit-finished"); }
void on_commit(GtkIMContext*, const char* text, gpointer object) { g_signal_emit_by_name(object, "committed", text); }

void on_purpose(GObject* object, GParamSpec*, gpointer) {
    const auto purpose = webkit_input_method_context_get_input_purpose(WEBKIT_INPUT_METHOD_CONTEXT(object));
    const bool secret = purpose == WEBKIT_INPUT_PURPOSE_PASSWORD;
    g_object_set(self_of(object)->method, "input-purpose",
                 secret ? GTK_INPUT_PURPOSE_PASSWORD : GTK_INPUT_PURPOSE_FREE_FORM, nullptr);
}

void on_view_destroyed(GtkWidget*, gpointer object) {
    gtk_im_context_set_client_widget(self_of(object)->keys, nullptr);
    gtk_im_context_set_client_widget(self_of(object)->method, nullptr);
}

void set_enable_preedit(WebKitInputMethodContext* context, gboolean enabled) {
    gtk_im_context_set_use_preedit(self_of(context)->keys, enabled);
    gtk_im_context_set_use_preedit(self_of(context)->method, enabled);
}

void get_preedit(WebKitInputMethodContext* context, char** text, GList** underlines, guint* cursor) {
    char* composed = nullptr;
    int at = 0;
    gtk_im_context_get_preedit_string(self_of(context)->composing, &composed, nullptr, &at);
    if (underlines != nullptr) {
        const auto length = static_cast<guint>(g_utf8_strlen(composed, -1));
        *underlines = length > 0 ? g_list_append(nullptr, webkit_input_method_underline_new(0, length)) : nullptr;
    }
    if (cursor != nullptr) *cursor = static_cast<guint>(std::max(at, 0));
    if (text != nullptr) {
        *text = composed;
    } else {
        g_free(composed);
    }
}

gboolean filter_key_event(WebKitInputMethodContext* context, GdkEvent* event) {
    return gtk_im_context_filter_keypress(self_of(context)->keys, event);
}

void notify_focus_in(WebKitInputMethodContext* context) {
    gtk_im_context_focus_in(self_of(context)->keys);
    gtk_im_context_focus_in(self_of(context)->method);
}
void notify_focus_out(WebKitInputMethodContext* context) {
    gtk_im_context_focus_out(self_of(context)->keys);
    gtk_im_context_focus_out(self_of(context)->method);
}

void notify_cursor_area(WebKitInputMethodContext* context, int x, int y, int width, int height) {
    const GdkRectangle area{x, y, width, height};
    gtk_im_context_set_cursor_location(self_of(context)->method, &area);
}

void reset(WebKitInputMethodContext* context) {
    gtk_im_context_reset(self_of(context)->keys);
    gtk_im_context_reset(self_of(context)->method);
}

void dispose(GObject* object) {
    PanelInput* self = self_of(object);
    self->composing = nullptr;
    g_clear_object(&self->keys);
    g_clear_object(&self->method);
    g_parent->dispose(object);
}

void init_class(gpointer type, gpointer) {
    g_parent = G_OBJECT_CLASS(g_type_class_peek_parent(type));
    G_OBJECT_CLASS(type)->dispose = dispose;
    WebKitInputMethodContextClass* context = WEBKIT_INPUT_METHOD_CONTEXT_CLASS(type);
    context->set_enable_preedit = set_enable_preedit;
    context->get_preedit = get_preedit;
    context->filter_key_event = filter_key_event;
    context->notify_focus_in = notify_focus_in;
    context->notify_focus_out = notify_focus_out;
    context->notify_cursor_area = notify_cursor_area;
    context->reset = reset;
}

void init(GTypeInstance* instance, gpointer) {
    PanelInput* self = self_of(instance);
    self->keys = gtk_im_context_simple_new();
    self->method = gtk_im_multicontext_new();
    gtk_im_multicontext_set_context_id(GTK_IM_MULTICONTEXT(self->method), "wayland");
    self->composing = self->keys;
    for (GtkIMContext* from : {self->keys, self->method}) {
        g_signal_connect_object(from, "preedit-start", G_CALLBACK(on_start), self, G_CONNECT_DEFAULT);
        g_signal_connect_object(from, "preedit-changed", G_CALLBACK(on_changed), self, G_CONNECT_DEFAULT);
        g_signal_connect_object(from, "preedit-end", G_CALLBACK(on_end), self, G_CONNECT_DEFAULT);
        g_signal_connect_object(from, "commit", G_CALLBACK(on_commit), self, G_CONNECT_DEFAULT);
    }
    g_signal_connect(self, "notify::input-purpose", G_CALLBACK(on_purpose), nullptr);
}

GType panel_input_type() {
    static const GType type =
        g_type_register_static_simple(WEBKIT_TYPE_INPUT_METHOD_CONTEXT, "NightcapPanelInput", sizeof(PanelInputClass),
                                      init_class, sizeof(PanelInput), init, G_TYPE_FLAG_NONE);
    return type;
}

}

namespace nightcap::webview {

void use_panel_input(WebKitWebView* view) {
    auto* input = static_cast<PanelInput*>(g_object_new(panel_input_type(), nullptr));
    gtk_im_context_set_client_widget(input->keys, GTK_WIDGET(view));
    gtk_im_context_set_client_widget(input->method, GTK_WIDGET(view));
    g_signal_connect_object(view, "destroy", G_CALLBACK(on_view_destroyed), input, G_CONNECT_DEFAULT);
    webkit_web_view_set_input_method_context(view, WEBKIT_INPUT_METHOD_CONTEXT(input));
    g_object_unref(input);
}

}
