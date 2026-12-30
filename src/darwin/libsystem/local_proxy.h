// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <netinet/in.h>

namespace nightcap::darwin {

// Call before each IPv4 connection. When `peer` is the proxy set_local_proxy named, the program listening there may
// read this process's memory from now on, though it didn't start it. Yama refuses that otherwise.
void allow_local_proxy(const sockaddr_in& peer);

}  // namespace nightcap::darwin
