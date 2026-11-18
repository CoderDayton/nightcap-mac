// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <webkit/webkit.h>

namespace nightcap::webview {

struct Surface;

bool connect_bridge(Surface& surface, WebKitUserContentManager* content);

}
