// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "foundation/fnd.h"
#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

enum class PrintKind { session = 1, page_format, settings, paper };

// A +1 PrintCore object with macOS's defaults: no printer, the locale's paper, every page.
fnd::Id new_print_object(PrintKind kind);

// ApplicationServices' PM* printing calls.
void register_printing(loader::HostLibrary& library);

}  // namespace nightcap::darwin
