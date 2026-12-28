// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>

#include "nightcap/loader/host_library.h"

#ifdef NIGHTCAP_EXPORT_STRESS
#include "export_stress.h"
#endif

namespace nightcap::darwin {

// Names are Mach-O names, with the leading underscore.
template <typename T>
void define(loader::HostLibrary& library, std::string name, T* address) {
#ifdef NIGHTCAP_EXPORT_STRESS
    stress::note(name, address);
#endif
    library.define(std::move(name), reinterpret_cast<const void*>(address));
}

void register_errno(loader::HostLibrary& library);
void register_string(loader::HostLibrary& library);
void register_stdlib(loader::HostLibrary& library);
void register_sort(loader::HostLibrary& library);
void register_ctype(loader::HostLibrary& library);
void register_locale(loader::HostLibrary& library);
void register_thread(loader::HostLibrary& library);
void register_sync(loader::HostLibrary& library);
void register_math(loader::HostLibrary& library);
void register_file(loader::HostLibrary& library);
void register_memory(loader::HostLibrary& library);
void register_resource(loader::HostLibrary& library);
void register_stdio(loader::HostLibrary& library);
void register_net(loader::HostLibrary& library);
void register_signal(loader::HostLibrary& library);
void register_sysctl(loader::HostLibrary& library);
void register_system(loader::HostLibrary& library);
void register_dyld(loader::HostLibrary& library);
void register_mach(loader::HostLibrary& library);
void register_mach_info(loader::HostLibrary& library);
void register_blocks(loader::HostLibrary& library);
void register_dispatch(loader::HostLibrary& library);
void register_malloc_zone(loader::HostLibrary& library);
void register_misc(loader::HostLibrary& library);
void register_ipc(loader::HostLibrary& library);
void register_spawn(loader::HostLibrary& library);
void register_event(loader::HostLibrary& library);
void register_dl(loader::HostLibrary& library);
void register_fsevents(loader::HostLibrary& library);
void register_mach_task(loader::HostLibrary& library);
void register_unix_extras(loader::HostLibrary& library);
void register_atomic(loader::HostLibrary& library);
void register_common_crypto(loader::HostLibrary& library);
void register_sysv_ipc(loader::HostLibrary& library);
void register_cf_socket(loader::HostLibrary& library);
void register_cf_property_list(loader::HostLibrary& library);
void register_cf_attributed_string(loader::HostLibrary& library);
void register_cf_volumes(loader::HostLibrary& library);
void register_disk_arbitration(loader::HostLibrary& library);
void register_image_io(loader::HostLibrary& library);
void register_proxy_autoconfig(loader::HostLibrary& library);
void register_gss(loader::HostLibrary& library);
void register_security_x509(loader::HostLibrary& library);
void register_security_tls(loader::HostLibrary& library);
void register_security_system(loader::HostLibrary& library);

}
