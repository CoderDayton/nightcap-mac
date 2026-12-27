// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// libc calls whose Darwin and glibc layouts agree, so Mach-O code reaches the
// host's own: option parsing, the time zone globals, wide-string compare and
// plain process calls.

#include <getopt.h>
#include <time.h>
#include <unistd.h>

#include <cwchar>

#include "errno.h"
#include "kqueue.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

int darwin_dup(int fd) {
    const int copy = host_call([&] { return ::dup(fd); });
    share_kqueue(fd, copy);
    return copy;
}

}  // namespace

void register_unix_extras(loader::HostLibrary& library) {
    define(library, "_getopt_long", &::getopt_long);
    define(library, "_optarg", &::optarg);
    define(library, "_optind", &::optind);
    define(library, "_tzset", &::tzset);
    define(library, "_tzname", &::tzname);
    define(library, "_daylight", &::daylight);
    define(library, "_wcsncmp", &::wcsncmp);
    define(library, "_dup", &darwin_dup);
    define(library, "_setpgid", &ErrnoCall<&::setpgid>::call);
    define(library, "_chroot", &ErrnoCall<&::chroot>::call);
    define(library, "_getentropy", &ErrnoCall<&::getentropy>::call);
}

}  // namespace nightcap::darwin
