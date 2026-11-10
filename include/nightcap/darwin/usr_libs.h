// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

loader::HostLibrary make_libbsm();

// /usr/lib/libresolv.9.dylib: the resolver entry points take no part in
// lookups, which go through getaddrinfo.
loader::HostLibrary make_libresolv();

}
