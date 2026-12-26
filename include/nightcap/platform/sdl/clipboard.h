// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>

#include "nightcap/base/result.h"

namespace nightcap::platform {

Result<std::string> ReadClipboardText();
Result<void> WriteClipboardText(const std::string& text);
Result<void> WriteClipboardPng(std::string png);

}
