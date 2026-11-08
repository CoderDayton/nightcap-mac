// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <dirent.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>
#include <wchar.h>

#include <cerrno>
#include <type_traits>

#include "../errno.h"
#include "../registry.h"

namespace nightcap::darwin::generated {

// The Darwin declaration's return type. C++ overloads some C functions
// (strchr returns const char* for a const argument), so pointer results may
// need their constness dropped to match.
template <typename R, typename T>
R forward(T value) {
  if constexpr (std::is_pointer_v<R> && std::is_pointer_v<T>) {
    return const_cast<R>(value);
  } else {
    return static_cast<R>(value);
  }
}

void register_functions(loader::HostLibrary& library);

}
