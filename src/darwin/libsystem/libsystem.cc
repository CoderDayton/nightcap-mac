// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/libsystem.h"

#include <string>

#include "generated/forward.h"
#include "registry.h"

namespace nightcap::darwin {

loader::HostLibrary make_libsystem() {
    loader::HostLibrary library{std::string(kLibSystemInstallName)};
    generated::register_functions(library);
    register_errno(library);
    register_string(library);
    register_stdlib(library);
    register_sort(library);
    register_ctype(library);
    register_locale(library);
    register_thread(library);
    register_sync(library);
    register_math(library);
    register_file(library);
    register_memory(library);
    register_resource(library);
    register_stdio(library);
    register_net(library);
    register_signal(library);
    register_sysctl(library);
    register_system(library);
    register_dyld(library);
    register_mach(library);
    register_mach_info(library);
    register_mach_task(library);
    register_unix_extras(library);
    register_blocks(library);
    register_dispatch(library);
    register_malloc_zone(library);
    register_misc(library);
    register_ipc(library);
    register_spawn(library);
    register_event(library);
    register_dl(library);
    register_atomic(library);
    register_common_crypto(library);
    register_sysv_ipc(library);
    return library;
}

}
