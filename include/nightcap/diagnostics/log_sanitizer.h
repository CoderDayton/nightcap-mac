// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace nightcap::diagnostics {

inline constexpr std::size_t kMaximumKeptLineBytes = 1024;

bool IsDiagnosticToken(std::string_view text);

std::string RedactHome(std::string_view line, std::string_view home);

std::string SanitizeSupportLog(std::string_view tail, std::string_view home);

}
