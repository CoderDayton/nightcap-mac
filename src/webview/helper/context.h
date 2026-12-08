// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <gtk/gtk.h>
#include <webkit/webkit.h>

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "cookie_sync.h"
#include "helper/link.h"
#include "host_environment.h"
#include "navigation_holds.h"
#include "nightcap/webview/protocol.h"

namespace nightcap::webview {

struct Surface;

struct Context {
    Start start;
    HostEnvironment environment;
    GtkApplication* application = nullptr;
    WebKitNetworkSession* session = nullptr;
    Link link;
    CookieSync cookies;
    NavigationHolds holds;
    std::unordered_map<std::uint32_t, std::pair<WebKitPolicyDecision*, std::string>> held;
    guint hold_timer = 0;
    std::vector<std::unique_ptr<Surface>> surfaces;
    Surface* primary = nullptr;
    bool host_decides = false;
    bool terminating = false;
    bool startup_failed = false;

    void terminate(const char* reason);
    bool send(const Event& event, const char* failure);
};

}
