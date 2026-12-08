// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// libc calls whose Darwin and glibc layouts agree, so Mach-O code reaches the
// host's own: option parsing, the time zone globals and wide-string compare.

#include <getopt.h>
#include <time.h>

#include <cwchar>

#include "registry.h"

namespace nightcap::darwin {

void register_unix_extras(loader::HostLibrary& library) {
    define(library, "_getopt_long", &::getopt_long);
    define(library, "_optarg", &::optarg);
    define(library, "_optind", &::optind);
    define(library, "_tzset", &::tzset);
    define(library, "_tzname", &::tzname);
    define(library, "_daylight", &::daylight);
    define(library, "_wcsncmp", &::wcsncmp);
}

}  // namespace nightcap::darwin
