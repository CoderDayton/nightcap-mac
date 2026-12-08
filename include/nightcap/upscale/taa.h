// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPSCALE_TAA_H_
#define NIGHTCAP_UPSCALE_TAA_H_

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "nightcap/upscale/upscaler.h"

namespace nightcap::upscale {

// Temporal anti-aliasing in one pass, for a scene drawn at the display's size.
class Taa final : public Upscaler {
public:
    static Result<std::unique_ptr<Taa>> Create(const graphics::VulkanDevice& device, std::mutex& queue_lock);
    ~Taa() override;

    const char* name() const override { return "TAA"; }

private:
    Taa(const graphics::VulkanDevice& device, std::mutex& queue_lock) : Upscaler(device, queue_lock) {}
    Result<void> Init();
    Result<void> MakeImages(VkExtent2D render, VkExtent2D display) override;
    void Prepare(VkCommandBuffer commands) override;
    std::vector<Image*> Images() override;
    Result<void> RecordPasses(VkCommandBuffer commands, const SceneInputs& inputs, const Frame& frame) override;
    // The history just written holds the result's colour.
    bool UsesOutput() const override { return false; }
    VkImageView Shown() const override { return history_[at_ ^ 1U].view; }
    // The resolve reads a single-sample scene's depth directly; a multisampled one still needs the depth pass.
    bool ConvertsDepth(const SceneInputs& inputs) const override { return inputs.depth_samples == 1; }

    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    std::array<Image, 2> history_;
    std::array<Image, 2> luma_;
    std::uint32_t at_ = 0;
    std::array<float, 2> previous_jitter_{};
};

}  // namespace nightcap::upscale

#endif
