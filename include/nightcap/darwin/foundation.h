// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

inline constexpr std::string_view kFoundationInstallName =
    "/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation";
inline constexpr std::string_view kCoreFoundationInstallName =
    "/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation";

// Nightcap's Foundation, written on its Objective-C runtime. Add libobjc
// first: the classes are defined into that runtime on the first call.
loader::HostLibrary make_foundation();

// String constants of frameworks whose classes are stand-ins.
loader::HostLibrary make_avfoundation();
loader::HostLibrary make_contacts();
loader::HostLibrary make_coreml();
loader::HostLibrary make_usernotifications();
// WKWebView shows its page in the nightcap_webview_helper process.
loader::HostLibrary make_webkit();
loader::HostLibrary make_corehaptics();
loader::HostLibrary make_gamecontroller();
// UTType and the image, movie, text and audio types.
loader::HostLibrary make_uniformtypeidentifiers();
loader::HostLibrary make_cfnetwork();
loader::HostLibrary make_diskarbitration();
loader::HostLibrary make_gss();
loader::HostLibrary make_imageio();
loader::HostLibrary make_libxml2();
// Radial stick deadzone, 0 (off) to 0.5 of the stick's travel; the rest is
// rescaled to the full range. Roblox's own deadzone still applies on top.
void set_stick_deadzone(double fraction);

// Only what Foundation's own objects need so far: the class that the
// compiler's @"..." literals point at.
loader::HostLibrary make_corefoundation();

// The address of an Objective-C class symbol no framework we implement defines:
// a stand-in class whose messages log once and return nil. Null for other symbols.
std::optional<std::uintptr_t> missing_class_address(std::string_view symbol);

// The directory NSBundle reports as the main bundle (RobloxPlayer.app).
void set_main_bundle_path(std::string path);

// Files NSFileManager reports as missing, by absolute path.
void set_hidden_files(std::vector<std::string> paths);

using RelaunchHandler = bool (*)(const std::vector<std::string>& arguments);
void set_relaunch_handler(std::string executable, RelaunchHandler handler);

using NotificationHandler = void (*)(std::string title, std::string body);
void set_notification_handler(NotificationHandler handler);

using BrowserHandler = bool (*)(const std::string& url);
void set_browser_handler(BrowserHandler handler);

// Local files the client gives to the desktop. With no handler set, as for the Player, every request is refused.
enum class FileRequest { kOpen, kShowInFolder, kTrash };
using FileHandler = bool (*)(FileRequest request, const std::string& path);
void set_file_handler(FileHandler handler);

// Ad web views then load nothing and show nothing; the client's calls on them still succeed.
void set_inert_ads(bool inert);

struct HttpCookie {
    std::string name;
    std::string value;
    std::string domain;
    std::string path;
    bool secure = false;
    double expires = 0;
    bool operator==(const HttpCookie&) const = default;
};
struct CookieStore {
    using Load = std::vector<HttpCookie> (*)();
    using Save = void (*)(const std::vector<HttpCookie>& cookies);
    Load load = nullptr;
    Save save = nullptr;
};
void set_cookie_store(CookieStore store);

// Writes the client's user defaults to $HOME/Library/Preferences/<bundle id>.plist if any changed.
void flush_user_defaults();

}
