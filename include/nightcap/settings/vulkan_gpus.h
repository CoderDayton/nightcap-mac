// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>

#include "nightcap/settings/services.h"

namespace nightcap::settings {

// Lists the GPUs Vulkan offers that Nightcap can render on.
std::shared_ptr<GpuSource> MakeVulkanGpuSource();

}
