// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string_view>

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

inline constexpr std::string_view kSecurityInstallName =
    "/System/Library/Frameworks/Security.framework/Versions/A/Security";
inline constexpr std::string_view kCoreTextInstallName =
    "/System/Library/Frameworks/CoreText.framework/Versions/A/CoreText";

// Generic-password keychain items (SecItemAdd, SecItemCopyMatching, SecItemDelete),
// kept in `$XDG_DATA_HOME/nightcap/keychain` (mode 0600).
loader::HostLibrary make_security();

// A named keychain apart from the default one: `$XDG_DATA_HOME/nightcap/<name>/keychain`, and keyring accounts
// prefixed `<name>:`. Empty is the default keychain.
void set_keychain_name(std::string_view name);

// The CoreText type IDs. No object in this layer is a CTFont or CTRun, so
// CFGetTypeID never returns either.
loader::HostLibrary make_coretext();

}  // namespace nightcap::darwin
