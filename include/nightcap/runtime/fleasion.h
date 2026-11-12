// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_FLEASION_H_
#define NIGHTCAP_RUNTIME_FLEASION_H_

namespace nightcap::runtime {

// True when something accepts TCP connections on 127.0.0.1:`port` within
// `timeout_ms`. Env mode needs Fleasion's proxy up before Roblox starts.
bool FleasionProxyReachable(int port, int timeout_ms);

}

#endif
