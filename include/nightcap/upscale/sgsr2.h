// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPSCALE_SGSR2_H_
#define NIGHTCAP_UPSCALE_SGSR2_H_

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "nightcap/upscale/upscaler.h"

namespace nightcap::upscale {

class Sgsr2 final : public Upscaler {
public:
    static Result<std::unique_ptr<Sgsr2>> Create(const graphics::VulkanDevice& device, std::mutex& queue_lock);
    ~Sgsr2() override;

    const char* name() const override { return "SGSR 2"; }

private:
    Sgsr2(const graphics::VulkanDevice& device, std::mutex& queue_lock) : Upscaler(device, queue_lock) {}
    Result<void> Init();
    Result<void> MakeImages(VkExtent2D render, VkExtent2D display) override;
    void Prepare(VkCommandBuffer commands) override;
    std::vector<Image*> Images() override;
    Result<void> RecordPasses(VkCommandBuffer commands, const SceneInputs& inputs, const Frame& frame) override;
    void Measure(std::size_t slot);

    VkDescriptorSetLayout pass_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout pass_pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline convert_ = VK_NULL_HANDLE;
    VkPipeline upscale_ = VK_NULL_HANDLE;
    // NIGHTCAP_SGSR2_MEASURE: SGSR 2's history error sums, one slot a frame.
    VkBuffer measured_ = VK_NULL_HANDLE;
    VmaAllocation_T* measured_memory_ = nullptr;
    void* measured_mapped_ = nullptr;
    std::array<std::uint64_t, 11> measured_sums_{};

    std::array<float, 2> previous_jitter_{};
    Image velocity_;
    Image motion_;
    // This frame's luma at luma_at_ and the last one's beside it, for the
    // camera-held motion's patch match.
    std::array<Image, 2> luma_;
    std::uint32_t luma_at_ = 0;
    Image reactive_;
    std::array<Image, 2> history_;
    std::uint32_t history_at_ = 0;
};

}  // namespace nightcap::upscale

#endif
