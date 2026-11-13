// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_PLATFORM_APPLICATION_H_
#define NIGHTCAP_PLATFORM_APPLICATION_H_

#include "nightcap/base/status.h"

struct SDL_Window;

namespace nightcap::platform {

inline constexpr char kApplicationName[] = "Nightcap";
// Matches the desktop file and icon name, so compositors group the window
// with its launcher.
inline constexpr char kApplicationId[] = "io.github.CoderDayton.nightcap-next";

// Call before SDL initializes video.
Status ConfigureSdlApplicationMetadata();

// X11 needs this for _NET_WM_ICON; Wayland takes the icon from the app ID.
Status ApplySdlWindowIcon(SDL_Window* window);

}

#endif  // NIGHTCAP_PLATFORM_APPLICATION_H_
