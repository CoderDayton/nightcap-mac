// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <webkit/webkit.h>

#include "helper/context.h"

namespace nightcap::webview {

bool create_session(Context& context);
void run_cookie_actions(Context& context, CookieSync::Actions actions);
gboolean on_authenticate(WebKitWebView* view, WebKitAuthenticationRequest* request, gpointer context);

}
