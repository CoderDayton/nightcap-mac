// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include <SDL3/SDL.h>

#include <string>
#include <utility>

#include "nightcap/platform/application.h"
#include "sdl_error.h"
#include "window_icon_png.h"

namespace nightcap::platform {

Status ConfigureSdlApplicationMetadata() {
  if (!SDL_SetAppMetadata(kApplicationName, NIGHTCAP_PROJECT_VERSION, kApplicationId)) {
    return SdlError("SDL_SetAppMetadata");
  }
  if (!SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_TYPE_STRING, "game")) {
    return SdlError("SDL_SetAppMetadataProperty(type)");
  }
  return Status::Ok();
}

Status ApplySdlWindowIcon(SDL_Window* window) {
  if (window == nullptr) return Status::Error(StatusCode::kInvalidArgument, "SDL window must not be null");
  SDL_IOStream* stream = SDL_IOFromConstMem(kWindowIconPng, sizeof(kWindowIconPng));
  if (stream == nullptr) return SdlError("SDL_IOFromConstMem(window icon)");
  SDL_Surface* icon = SDL_LoadPNG_IO(stream, true);
  if (icon == nullptr) return SdlError("SDL_LoadPNG_IO(window icon)");
  Status status = SDL_SetWindowIcon(window, icon) ? Status::Ok() : SdlError("SDL_SetWindowIcon");
  SDL_DestroySurface(icon);
  return status;
}

}  // namespace nightcap::platform
