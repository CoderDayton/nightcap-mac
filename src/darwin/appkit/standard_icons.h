// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

// The message box icons Icon Services hands out: information, warning, error and question. Studio only; every other icon
// is "not found", for which Qt has a picture of its own.
void define_icon_lookup(loader::HostLibrary& core_services);
void define_icon_drawing(loader::HostLibrary& application_services);

}  // namespace nightcap::darwin
