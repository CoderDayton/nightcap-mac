// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/platform/sdl/clipboard.h"

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_stdinc.h>

#include <cstddef>
#include <memory>
#include <utility>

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

Result<void> WriteClipboardPng(std::string png) {
    const char* type = "image/png";
    const auto read = [](void* held, const char*, std::size_t* size) -> const void* {
        const auto* bytes = static_cast<const std::string*>(held);
        *size = bytes->size();
        return bytes->data();
    };
    // SDL holds the bytes until the clipboard changes, also when the call fails.
    const auto drop = [](void* held) { delete static_cast<std::string*>(held); };
    if (!SDL_SetClipboardData(read, drop, new std::string(std::move(png)), &type, 1))
        return SdlFailure("SDL_SetClipboardData");
    return {};
}

}
