// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Which app opens Roblox's join links (roblox-player: and roblox:), Studio's links (roblox-studio: from the website's
// Edit button and roblox-studio-auth: from the browser's sign-in) and place files, read and set in mimeapps.list the way
// `xdg-mime default` does.

#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/runtime/env.h"

namespace nightcap::desktop {

enum class LinkKind { kJoin, kStudio, kPlaceFiles };

struct RobloxLinkDefaults {
    // Empty when no list names an app.
    std::string player;
    std::string deeplink;
    std::string studio_sign_in;
    std::string studio_edit;
    std::string place_files;
};

// With `application_dirs`, apps that aren't installed in one of them are skipped.
RobloxLinkDefaults roblox_link_defaults(const std::vector<std::filesystem::path>& lookup,
                                        const std::vector<std::filesystem::path>& application_dirs = {});
// Puts `entry` first for the links of `kind`, keeping the apps already named after it.
Result<void> set_roblox_link_default(const std::filesystem::path& user_file, std::string_view entry,
                                     LinkKind kind = LinkKind::kJoin);
Result<void> clear_roblox_link_default(const std::filesystem::path& user_file, std::string_view entry,
                                       LinkKind kind = LinkKind::kJoin);
std::string desktop_entry_name(const std::vector<std::filesystem::path>& application_dirs, std::string_view entry);

// Lets the Flatpak write the desktop's mimeapps.list; it applies from Nightcap's next start. Flatpak shares only a
// file that exists, and a desktop that never changed a default has none yet.
inline constexpr char kFlatpakLinksGrant[] =
    "touch \"${XDG_CONFIG_HOME:-$HOME/.config}/mimeapps.list\" && "
    "flatpak override --user --filesystem=xdg-config/mimeapps.list io.github.CoderDayton.nightcap-mac";
// The desktop's mimeapps.list as kFlatpakLinksGrant shares it; empty outside a Flatpak or until it is shared.
std::filesystem::path flatpak_shared_link_list(const runtime::Environment& environment,
                                               const std::filesystem::path& home);

}
