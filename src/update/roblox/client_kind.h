// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_ROBLOX_CLIENT_KIND_H_
#define NIGHTCAP_UPDATE_ROBLOX_CLIENT_KIND_H_

#include <string>
#include <string_view>

namespace nightcap::update {

// Which of Roblox's Mac apps a payload holds; everything else about a payload is shared.
struct ClientKind {
    std::string_view channel;  // Roblox's name for it in client-version lookups and payload metadata
    std::string_view app;
    std::string_view executable;  // CFBundleExecutable, under Contents/MacOS
    std::string_view archive;     // the CDN file after "<client version>-"
    std::string_view display;
    // Mac frameworks are built from relative links; only an app that ships frameworks may contain them.
    bool framework_links;

    std::string ExecutableInApp() const { return "Contents/MacOS/" + std::string(executable); }
};

inline constexpr ClientKind kPlayerClient{"MacPlayer",        "RobloxPlayer.app", "RobloxPlayer",
                                          "RobloxPlayer.zip", "Roblox",           false};
inline constexpr ClientKind kStudioClient{"MacStudio",           "RobloxStudio.app", "RobloxStudio",
                                          "RobloxStudioApp.zip", "Roblox Studio",    true};

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_ROBLOX_CLIENT_KIND_H_
