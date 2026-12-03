// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/settings/vulkan_gpus.h"

#include "nightcap/graphics/vulkan_gpus.h"

namespace nightcap::settings {
namespace {

class VulkanGpuSource final : public GpuSource {
 public:
  Result<std::vector<DeviceOption>> List() override {
    Result<std::vector<graphics::DeviceCandidate>> gpus = graphics::ListGpus();
    if (!gpus) return fail(gpus.error().message);
    std::vector<DeviceOption> out;
    for (graphics::GpuChoice& choice : graphics::GpuChoices(*gpus)) {
      out.push_back({std::move(choice.value), std::move(choice.label)});
    }
    return out;
  }
};

}

std::shared_ptr<GpuSource> MakeVulkanGpuSource() { return std::make_shared<VulkanGpuSource>(); }

}
