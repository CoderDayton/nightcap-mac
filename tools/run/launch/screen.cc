// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch/screen.h"

#include <cstdio>

#include "nightcap/perf/vrr.h"
#ifdef NIGHTCAP_HAS_SDL
#include <SDL3/SDL_video.h>

#include "nightcap/platform/application.h"
#include "nightcap/platform/display_refresh.h"
#endif

namespace nightcap::run {

bool any_screen_can_do_vrr() {
    return nightcap::perf::VrrScreen(nightcap::perf::ReadVrrConnectors(), {}) !=
           nightcap::perf::VrrScreenState::kIncapable;
}

double primary_screen_hz() {
#ifdef NIGHTCAP_HAS_SDL
    if (const auto started = nightcap::platform::StartSdlApplication(); !started) {
        std::fprintf(stderr, "[nightcap] frame-rate cap: %s\n", started.error().message.c_str());
        return 0;
    }
    const double hz = nightcap::platform::QuerySdlDisplayRefreshCapabilities(SDL_GetPrimaryDisplay()).current_hz;
    std::fprintf(stderr, "[nightcap] frame-rate cap: the primary screen runs at %.2f Hz\n", hz);
    return hz;
#else
    return 0;
#endif
}

}
