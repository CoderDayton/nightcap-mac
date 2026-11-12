// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_PLATFORM_CLIPBOARD_H_
#define NIGHTCAP_PLATFORM_CLIPBOARD_H_

#include <memory>
#include <string>

#include "nightcap/base/status.h"

namespace nightcap::platform {

// UTF-8 clipboard text, used on the main thread. Never log the contents.
class TextClipboard {
 public:
  virtual ~TextClipboard() = default;

  virtual Status ReadText(std::string* text) = 0;
  virtual Status WriteText(const std::string& text) = 0;
};

// SDL's clipboard, for both X11 and Wayland.
std::unique_ptr<TextClipboard> CreateSdlTextClipboard();

}  // namespace nightcap::platform

#endif  // NIGHTCAP_PLATFORM_CLIPBOARD_H_
