// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/settings/vulkan_gpus.h"

#include <sys/wait.h>

#include <chrono>
#include <string_view>

#include "nightcap/graphics/vulkan_gpus.h"
#include "settings/services/updater_process.h"

namespace nightcap::settings {
namespace {

constexpr std::chrono::seconds kListTimeout{15};

class VulkanGpuSource final : public GpuSource {
public:
    explicit VulkanGpuSource(std::filesystem::path helper) : helper_(std::move(helper)) {}

    Result<std::vector<DeviceOption>> List() override {
        Result<HelperRun> run =
            RunHelper(helper_, {kListGpusArgument}, std::stop_token(), kListTimeout, "the GPU list");
        if (!run) return fail(run.error().message);
        if (!WIFEXITED(run->status) || WEXITSTATUS(run->status) != 0) {
            const std::string reason = LastLine(run->err);
            return fail(reason.empty() ? "the GPU list did not finish" : reason);
        }
        std::vector<DeviceOption> out;
        std::string_view rest = run->out;
        while (!rest.empty()) {
            const std::size_t end = rest.find('\n');
            const std::string_view line = rest.substr(0, end);
            rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
            const std::size_t tab = line.find('\t');
            if (tab == std::string_view::npos || tab == 0) continue;
            out.push_back({std::string(line.substr(0, tab)), std::string(line.substr(tab + 1))});
        }
        return out;
    }

private:
    std::filesystem::path helper_;
};

}

std::shared_ptr<GpuSource> MakeVulkanGpuSource(std::filesystem::path helper) {
    return std::make_shared<VulkanGpuSource>(std::move(helper));
}

int PrintGpuList(std::FILE* out) {
    Result<std::vector<graphics::DeviceCandidate>> gpus = graphics::ListGpus();
    if (!gpus) {
        std::fprintf(stderr, "%s\n", gpus.error().message.c_str());
        return 1;
    }
    for (const graphics::GpuChoice& choice : graphics::GpuChoices(*gpus)) {
        std::fprintf(out, "%s\t%s\n", choice.value.c_str(), choice.label.c_str());
    }
    return std::fflush(out) == 0 ? 0 : 1;
}

}
