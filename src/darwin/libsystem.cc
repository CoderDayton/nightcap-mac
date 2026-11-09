// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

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
  register_ctype(library);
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
  return library;
}

}
