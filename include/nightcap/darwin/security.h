// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <string_view>

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

inline constexpr std::string_view kSecurityInstallName = "/System/Library/Frameworks/Security.framework/Versions/A/Security";
inline constexpr std::string_view kCoreTextInstallName = "/System/Library/Frameworks/CoreText.framework/Versions/A/CoreText";

// Generic-password keychain items (SecItemAdd, SecItemCopyMatching, SecItemDelete),
// kept in `$XDG_DATA_HOME/nightcap/keychain` (mode 0600).
loader::HostLibrary make_security();

// The CoreText type IDs. No object in this layer is a CTFont or CTRun, so
// CFGetTypeID never returns either.
loader::HostLibrary make_coretext();

}  // namespace nightcap::darwin
