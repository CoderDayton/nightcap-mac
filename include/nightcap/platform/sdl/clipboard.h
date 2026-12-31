// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::platform {

Result<std::string> ReadClipboardText();
Result<void> WriteClipboardText(const std::string& text);
Result<void> WriteClipboardPng(std::string png);

// Each format is a MIME type and its bytes. One that is too large for the desktop to carry is left out, and the
// result says so.
Result<void> WriteClipboardFormats(const std::string& text, std::vector<std::pair<std::string, std::string>> formats);
Result<std::string> ReadClipboardFormat(const std::string& type);
std::vector<std::string> ClipboardTypes();
// Goes up when another program copies, counting from the first call.
std::uint64_t ClipboardChanges();

}
