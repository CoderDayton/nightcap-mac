// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace nightcap::perf::json {

void AppendString(std::string& out, std::string_view text);
void AppendInt(std::string& out, std::int64_t value);
void AppendUint(std::string& out, std::uint64_t value);
void AppendDouble(std::string& out, double value);

}
