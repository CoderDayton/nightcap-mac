// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <webkit/webkit.h>

namespace nightcap::webview {

// Lets a page in a panel take an input method's text from the panel's display. GTK's own way of doing that knows no
// accents or Compose, so keys still go through GTK's plain one.
void use_panel_input(WebKitWebView* view);

}
