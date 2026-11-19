// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/platform/application.h"

#include <SDL3/SDL.h>

#include "sdl_error.h"
#include "window_icon_png.h"

namespace nightcap::platform {
namespace {

SDL_Surface* g_icon = nullptr;

Status LoadIcon() {
  if (g_icon != nullptr) return Status::Ok();
  SDL_IOStream* stream = SDL_IOFromConstMem(kWindowIconPng, sizeof kWindowIconPng);
  if (stream == nullptr) return SdlError("SDL_IOFromConstMem(window icon)");
  g_icon = SDL_LoadPNG_IO(stream, true);
  return g_icon != nullptr ? Status::Ok() : SdlError("SDL_LoadPNG_IO(window icon)");
}

}

Status StartSdlApplication() {
  if (!SDL_SetAppMetadata(kApplicationName, NIGHTCAP_PROJECT_VERSION, kApplicationId)) {
    return SdlError("SDL_SetAppMetadata");
  }
  if (!SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_TYPE_STRING, "game")) {
    return SdlError("SDL_SetAppMetadataProperty(type)");
  }
  SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI, "composition");
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) return SdlError("SDL_Init");
  return Status::Ok();
}

void StopSdlApplication() {
  if (g_icon != nullptr) SDL_DestroySurface(g_icon);
  g_icon = nullptr;
  SDL_Quit();
}

Status ApplySdlWindowIcon(SDL_Window* window) {
  if (window == nullptr) return Status::Error(StatusCode::kInvalidArgument, "SDL window must not be null");
  if (const Status loaded = LoadIcon(); !loaded) return loaded;
  return SDL_SetWindowIcon(window, g_icon) ? Status::Ok() : SdlError("SDL_SetWindowIcon");
}

}
