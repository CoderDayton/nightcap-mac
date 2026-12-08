// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/platform/application.h"

#include <SDL3/SDL.h>

#include "sdl/error.h"
#include "window_icon_png.h"

namespace nightcap::platform {
namespace {

SDL_Surface* g_icon = nullptr;

Result<void> LoadIcon() {
    if (g_icon != nullptr) return {};
    SDL_IOStream* stream = SDL_IOFromConstMem(kWindowIconPng, sizeof kWindowIconPng);
    if (stream == nullptr) return SdlFailure("SDL_IOFromConstMem(window icon)");
    g_icon = SDL_LoadPNG_IO(stream, true);
    if (g_icon == nullptr) return SdlFailure("SDL_LoadPNG_IO(window icon)");
    return {};
}

}

const char* PreferredVideoDrivers(const char* wayland_display, const char* chosen) {
    const bool wayland = wayland_display != nullptr && wayland_display[0] != '\0';
    const bool user_chose = chosen != nullptr && chosen[0] != '\0';
    return wayland && !user_chose ? "wayland,x11" : nullptr;
}

Result<void> StartSdlApplication() {
    if (!SDL_SetAppMetadata(kApplicationName, NIGHTCAP_PROJECT_VERSION, kApplicationId)) {
        return SdlFailure("SDL_SetAppMetadata");
    }
    if (!SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_TYPE_STRING, "game")) {
        return SdlFailure("SDL_SetAppMetadataProperty(type)");
    }
    SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI, "composition");
    // XWayland can't hold a visible cursor still, so the grab hides it there.
    const char* chosen = SDL_getenv("SDL_VIDEO_DRIVER");
    if (chosen == nullptr) chosen = SDL_getenv("SDL_VIDEODRIVER");
    if (const char* drivers = PreferredVideoDrivers(SDL_getenv("WAYLAND_DISPLAY"), chosen)) {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, drivers);
    }
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) return SdlFailure("SDL_Init");
    return {};
}

void StopSdlApplication() {
    if (g_icon != nullptr) SDL_DestroySurface(g_icon);
    g_icon = nullptr;
    SDL_Quit();
}

Result<void> ApplySdlWindowIcon(SDL_Window* window) {
    if (window == nullptr) return fail("SDL window must not be null");
    NIGHTCAP_TRY_VOID(LoadIcon());
    if (!SDL_SetWindowIcon(window, g_icon)) return SdlFailure("SDL_SetWindowIcon");
    return {};
}

}
