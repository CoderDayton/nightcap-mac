// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "nightcap/loader/linker.h"

namespace nightcap::run {

// Every Mac library Nightcap stands in for.
void add_mac_libraries(loader::Linker& linker);

}
