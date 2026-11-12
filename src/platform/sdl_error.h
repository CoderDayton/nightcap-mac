// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_PLATFORM_SDL_ERROR_H_
#define NIGHTCAP_PLATFORM_SDL_ERROR_H_

#include <SDL3/SDL_error.h>

#include <string>
#include <utility>

#include "nightcap/base/status.h"

namespace nightcap::platform {

inline Status SdlError(const char* operation) {
  std::string message = operation;
  message += " failed: ";
  const char* error = SDL_GetError();
  message += error != nullptr && error[0] != '\0' ? error : "unknown SDL error";
  return Status::Error(StatusCode::kPlatformError, std::move(message));
}

}  // namespace nightcap::platform

#endif  // NIGHTCAP_PLATFORM_SDL_ERROR_H_
