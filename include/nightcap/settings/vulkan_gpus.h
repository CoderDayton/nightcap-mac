// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdio>
#include <filesystem>
#include <memory>

#include "nightcap/settings/services.h"

namespace nightcap::settings {

// The argument that makes the launcher print its GPU list and exit.
inline constexpr const char* kListGpusArgument = "--list-gpus";

// Lists the GPUs Vulkan offers that Nightcap can render on by running `helper --list-gpus`, so the Vulkan driver
// (about 100 MiB with NVIDIA's, which stays loaded once opened) lives in that process and not in the caller.
std::shared_ptr<GpuSource> MakeVulkanGpuSource(std::filesystem::path helper);

// The helper's side: one "value<TAB>label" line per GPU on `out`; on failure the reason on stderr and 1.
int PrintGpuList(std::FILE* out);

}
