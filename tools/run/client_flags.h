// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string_view>

#include "nightcap/runtime/environment.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::run {

bool fflags_trace_enabled(const runtime::Environment& environment);
bool follow_opengl_flag(const runtime::Environment& environment, const runtime::Paths& paths);
void report_submitted_flags(std::string_view json);

}
