// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <optional>

#include "nightcap/base/result.h"
#include "nightcap/network/proxy.h"

namespace nightcap::network {

Result<std::optional<Proxy>> resolve_system_proxy(std::chrono::milliseconds timeout = std::chrono::seconds(3));

}
