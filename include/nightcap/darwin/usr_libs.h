// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

loader::HostLibrary make_libbsm();

// /usr/lib/libresolv.9.dylib: the resolver entry points take no part in
// lookups, which go through getaddrinfo.
loader::HostLibrary make_libresolv();

}
