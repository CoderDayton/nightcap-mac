// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/platform/sdl/clipboard.h"

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_stdinc.h>

#include <memory>

#include "error.h"

namespace nightcap::platform {
namespace {

struct SdlFree {
    void operator()(char* text) const { SDL_free(text); }
};

}

Result<std::string> ReadClipboardText() {
    SDL_ClearError();
    const std::unique_ptr<char, SdlFree> text(SDL_GetClipboardText());
    if (!text) return SdlFailure("SDL_GetClipboardText");
    return std::string(text.get());
}

Result<void> WriteClipboardText(const std::string& text) {
    if (!SDL_SetClipboardText(text.c_str())) return SdlFailure("SDL_SetClipboardText");
    return {};
}

}
