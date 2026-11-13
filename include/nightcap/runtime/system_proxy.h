// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_SYSTEM_PROXY_H_
#define NIGHTCAP_RUNTIME_SYSTEM_PROXY_H_

#include <optional>
#include <string>
#include <vector>

#include "nightcap/runtime/network_proxy.h"

namespace nightcap::runtime {

struct SystemProxyResult {
  std::optional<NetworkProxyConfig> proxy;
  std::string error;
  explicit operator bool() const { return error.empty(); }
};

SystemProxyResult SelectSystemProxy(const std::vector<std::string>& candidates);
SystemProxyResult ResolveSystemProxy();

}

#endif
