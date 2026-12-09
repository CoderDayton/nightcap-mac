// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPSCALE_FSR3_H_
#define NIGHTCAP_UPSCALE_FSR3_H_

#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "nightcap/upscale/upscaler.h"

namespace nightcap::upscale {

// AMD FidelityFX Super Resolution 3.1's upscaler: an inputs pass of ours
// for its motion vectors and reactive mask, then its seven passes.
class Fsr3 final : public Upscaler {
public:
    static Result<std::unique_ptr<Fsr3>> Create(const graphics::VulkanDevice& device, std::mutex& queue_lock);
    // What the device lacks for FSR 3.1, or null.
    static const char* Unsupported(const graphics::VulkanDevice& device);
    ~Fsr3() override;

    const char* name() const override { return "FSR 3.1"; }
    std::optional<DilatedScene> dilated() const override {
        return DilatedScene{dilated_depth_.view, dilated_motion_.view, previous_nearest_depth_.view};
    }

private:
    enum Pass {
        kInputs,
        kPrepareInputs,
        kLumaPyramid,
        kShadingChangePyramid,
        kShadingChange,
        kPrepareReactivity,
        kLumaInstability,
        kAccumulate,
        kPasses
    };
    struct Stage {
        VkDescriptorSetLayout set = VK_NULL_HANDLE;
        VkPipelineLayout layout = VK_NULL_HANDLE;
        VkPipeline pipeline = VK_NULL_HANDLE;
    };

    Fsr3(const graphics::VulkanDevice& device, std::mutex& queue_lock) : Upscaler(device, queue_lock) {}
    Result<void> Init();
    Result<void> MakeImages(VkExtent2D render, VkExtent2D display) override;
    void Prepare(VkCommandBuffer commands) override;
    std::vector<Image*> Images() override;
    Result<void> RecordPasses(VkCommandBuffer commands, const SceneInputs& inputs, const Frame& frame) override;

    std::array<Stage, kPasses> stages_{};

    Image motion_;
    Image reactive_;
    // ToneLuma for held_motion.glsl's patch match, swapped each frame.
    std::array<Image, 2> held_luma_;
    // FidelityFX's, named as in its SDK; pairs swap each frame.
    std::array<Image, 2> accumulation_;
    std::array<Image, 2> luma_;
    std::array<Image, 2> upscaled_;
    std::array<Image, 2> luma_history_;
    // The farthest depth, then the luma instability: never needed together.
    Image intermediate_;
    Image shading_change_;
    Image new_locks_;
    Image spd_mips_;
    Image farthest_depth_mip1_;
    Image spd_atomic_;
    Image dilated_reactive_;
    Image frame_info_;
    Image dilated_motion_;
    Image dilated_depth_;
    Image previous_nearest_depth_;
    // 1x1 zeros: an exposure of 1 and no transparency.
    Image exposure_;
    Image transparency_;

    bool odd_ = false;
    float frame_index_ = 0.0F;
    float jitter_phases_ = 0.0F;
    std::array<float, 2> previous_jitter_{};
    std::optional<std::chrono::steady_clock::time_point> last_record_;
};

}  // namespace nightcap::upscale

#endif
