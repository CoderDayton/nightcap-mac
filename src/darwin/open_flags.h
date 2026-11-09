// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <fcntl.h>

#include "generated/abi.h"
#include "generated/translate.h"

namespace nightcap::darwin {

// Darwin open(2) flags as the host's, for open, fcntl and posix_spawn.
inline int host_open_flags(int darwin) {
  int host = (darwin & abi::DARWIN_O_ACCMODE) | generated::open_to_host(darwin);
  if (darwin & abi::DARWIN_O_SYMLINK) host |= O_PATH | O_NOFOLLOW;
  if (darwin & abi::DARWIN_O_NOFOLLOW_ANY) host |= O_NOFOLLOW;
  return host;
}

}
