// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sys/socket.h>

namespace nightcap::darwin {

// Writes as much as fits in *out_length and sets it to the full length, as the kernel does.
void sockaddr_to_darwin(const ::sockaddr* host, socklen_t length, void* out, socklen_t* out_length);

}
