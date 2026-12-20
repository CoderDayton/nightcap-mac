// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_PLATFORM_APPLICATION_H_
#define NIGHTCAP_PLATFORM_APPLICATION_H_

#include "nightcap/base/result.h"
#include "nightcap/identity.h"

struct SDL_Window;

namespace nightcap::platform {

inline constexpr const char (&kApplicationName)[sizeof(kAppName)] = kAppName;
// Matches the desktop file and icon name, so compositors group the window
// with its launcher.
inline constexpr const char (&kApplicationId)[sizeof(kAppId)] = kAppId;

// The video drivers to ask SDL for: native Wayland first on a Wayland session,
// where SDL would otherwise pick XWayland on compositors without fifo-v1. Null
// keeps SDL's own order, and a driver the user chose always wins.
const char* PreferredVideoDrivers(const char* wayland_display, const char* chosen);

// Before StartSdlApplication: Studio's windows carry its own app ID and icon,
// so they group with the Studio entry.
void UseStudioIdentity();

Result<void> StartSdlApplication();
void StopSdlApplication();

// X11 needs this for _NET_WM_ICON; Wayland takes the icon from the app ID.
Result<void> ApplySdlWindowIcon(SDL_Window* window);

}

#endif  // NIGHTCAP_PLATFORM_APPLICATION_H_
