// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

loader::HostLibrary make_libbsm();

// /usr/lib/libz.1.dylib: the system zlib.
loader::HostLibrary make_libz();

// /usr/lib/libresolv.9.dylib: lookups go through getaddrinfo; the resolver state
// only reports the name servers from /etc/resolv.conf.
loader::HostLibrary make_libresolv();

// /usr/lib/libiconv.2.dylib: glibc's iconv.
loader::HostLibrary make_libiconv();

}
