// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <gtk/gtk.h>
#include <webkit/webkit.h>

#include <string>

#include "helper/context.h"

namespace nightcap::webview {

struct Surface {
    Context* context = nullptr;
    GtkWindow* window = nullptr;
    WebKitWebView* view = nullptr;
    GtkRevealer* banner = nullptr;
    bool primary = false;
    bool retried = false;
    guint retry_timer = 0;
    bool load_failed = false;
    bool page_on_roblox = false;
    bool sign_in_handed = false;
    bool challenge_download = false;
    bool skip_next_response = false;
    bool csp_logged = false;
    std::string challenge_uri;
};

Surface* create_surface(Context& context, WebKitWebView* related, Surface* parent);
void set_banner(Surface& surface, bool shown);
void reload_page(Surface& surface);
void cancel_retry(Surface& surface);

}
