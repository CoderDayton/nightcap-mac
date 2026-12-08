// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace nightcap::desktop {

inline constexpr std::string_view kDesktopEntry = "io.github.CoderDayton.nightcap-mac";

struct NotificationCall {
    std::string bus_name;
    std::string object_path;
    std::string interface_name;
    std::string method;
    bool portal = false;
    std::string id;
    std::string app_name;
    std::string app_icon;
    std::string desktop_entry;
    std::string title;
    std::string body;
};

NotificationCall BuildNotificationCall(bool sandboxed, std::string_view title, std::string_view body,
                                       std::uint64_t sequence);

void ShowDesktopNotification(std::string title, std::string body);

}
