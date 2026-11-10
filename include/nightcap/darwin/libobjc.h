// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/loader/host_library.h"
#include "nightcap/loader/linker.h"

namespace nightcap::darwin {

inline constexpr std::string_view kLibObjcInstallName = "/usr/lib/libobjc.A.dylib";

loader::HostLibrary make_libobjc();

// Registers the runtime with a Linker, as libobjc registers with dyld: images
// are mapped (classes, categories, protocols, selector references) before any
// initializer runs, and +load runs before each image's own initializers.
// Call it before Linker::run_initializers, after add_host_library.
void attach_objc(loader::Linker& linker);

struct ObjcMapReport {
  std::size_t classes = 0, realized = 0, categories = 0, attached = 0, protocols = 0;
  std::vector<std::string> unrealized;  // classes whose superclass is not defined yet
};

// Maps the loaded images' classes without running any of their code. For
// probes; use attach_objc to run a program.
ObjcMapReport map_objc_images(loader::Linker& linker);

}
