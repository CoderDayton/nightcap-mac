// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <SDL3/SDL_error.h>

#include <string>
#include <string_view>

#include "nightcap/base/result.h"

namespace nightcap::platform {

inline std::unexpected<Error> SdlFailure(std::string_view operation) {
    const char* detail = SDL_GetError();
    const bool known = detail != nullptr && *detail != '\0';
    return fail(std::string(operation) + " failed: " + (known ? detail : "unknown SDL error"));
}

}
