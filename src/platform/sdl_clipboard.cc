// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_stdinc.h>

#include <memory>
#include <string>

#include "nightcap/platform/clipboard.h"
#include "sdl_error.h"

namespace nightcap::platform {
namespace {

class SdlTextClipboard final : public TextClipboard {
 public:
  Status ReadText(std::string* text) override {
    if (text == nullptr) return Status::Error(StatusCode::kInvalidArgument, "clipboard text output is required");
    text->clear();
    SDL_ClearError();
    char* clipboard_text = SDL_GetClipboardText();
    if (clipboard_text == nullptr) return SdlError("SDL_GetClipboardText");
    text->assign(clipboard_text);
    SDL_free(clipboard_text);
    return Status::Ok();
  }

  Status WriteText(const std::string& text) override {
    return SDL_SetClipboardText(text.c_str()) ? Status::Ok() : SdlError("SDL_SetClipboardText");
  }
};

}  // namespace

std::unique_ptr<TextClipboard> CreateSdlTextClipboard() { return std::make_unique<SdlTextClipboard>(); }

}  // namespace nightcap::platform
