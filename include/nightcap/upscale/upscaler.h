// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPSCALE_UPSCALER_H_
#define NIGHTCAP_UPSCALE_UPSCALER_H_

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/graphics/vulkan_device.h"
#include "nightcap/upscale/camera.h"
#include "nightcap/upscale/kind.h"
#include "nightcap/upscale/pass_host.h"
#include "nightcap/upscale/sharpen.h"

namespace nightcap::upscale {

// The client's 3D scene, drawn into the top-left `render` corner of its
// images, and the size it is shown at.
struct SceneInputs {
    VkImageView color = VK_NULL_HANDLE;
    VkImageLayout color_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    // Reverse-Z, one aspect only.
    VkImageView depth = VK_NULL_HANDLE;
    VkImageLayout depth_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    std::uint32_t depth_samples = 1;
    // The scene as it was before its first see-through draw, the size of
    // `render` or larger, for the reactive mask; none leaves the mask empty.
    VkImageView opaque = VK_NULL_HANDLE;
    VkImageLayout opaque_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkExtent2D render{};
    VkExtent2D display{};
    Reprojection camera;
    // Called before each GPU step with its name and with null after the last,
    // so a trace can time the steps apart; empty when nothing is timed.
    std::function<void(const char* step)> step;
};

// The render-size depth and motion FSR 3.1 dilated this frame, which frame
// generation reads rather than dilating them again. All in GENERAL.
struct DilatedScene {
    VkImageView depth = VK_NULL_HANDLE;
    VkImageView motion = VK_NULL_HANDLE;
    VkImageView previous_depth = VK_NULL_HANDLE;
};

// What SGSR 2 and FSR 3.1 share: the depth resolve and the SA-RCAS draw of
// the result.
class Upscaler : public PassHost {
public:
    static Result<std::unique_ptr<Upscaler>> Create(UpscalerKind kind, const graphics::VulkanDevice& device,
                                                    std::mutex& queue_lock);
    ~Upscaler() override;

    virtual const char* name() const = 0;
    // Outside rendering. The inputs must be in the layouts named.
    Result<void> Record(VkCommandBuffer commands, const SceneInputs& inputs);
    // Inside rendering: the last recorded result over `viewport`, as a Metal
    // viewport (top-left origin). The caller re-sends its own state after.
    Result<void> Draw(VkCommandBuffer commands, const DrawTarget& target, const VkViewport& viewport,
                      const VkRect2D& scissor);
    // The last recorded result, unsharpened, display-size in GENERAL.
    VkImageView result() const { return Shown(); }
    // Null for SGSR 2, whose result has no TRANSFER_SRC usage.
    VkImage result_image() const { return UsesOutput() ? output_.image : VK_NULL_HANDLE; }
    virtual std::optional<DilatedScene> dilated() const { return std::nullopt; }

protected:
    struct Frame {
        VkDescriptorPool pool = VK_NULL_HANDLE;
        VkDeviceSize offset = 0;
        void* mapped = nullptr;
        std::size_t slot = 0;
        VkImageView depth = VK_NULL_HANDLE;
        VkImageView previous_depth = VK_NULL_HANDLE;
        bool reset = true;
    };

    static constexpr VkDeviceSize kSlotBytes = 1024;

    Upscaler(const graphics::VulkanDevice& device, std::mutex& queue_lock) : PassHost(device, queue_lock) {}
    Result<void> Init(std::span<const VkDescriptorPoolSize> pool, std::uint32_t sets);
    const Image& output() const { return output_; }

private:
    // The subclass's own images, made on a resize after the shared ones; all
    // are in GENERAL by Prepare, which may clear them.
    virtual Result<void> MakeImages(VkExtent2D render, VkExtent2D display) = 0;
    virtual void Prepare(VkCommandBuffer commands) = 0;
    virtual std::vector<Image*> Images() = 0;
    virtual Result<void> RecordPasses(VkCommandBuffer commands, const SceneInputs& inputs, const Frame& frame) = 0;
    // The last result, which Draw sharpens: output() unless the subclass keeps it in an image of its own, which
    // then needs no output().
    virtual bool UsesOutput() const { return true; }
    virtual VkImageView Shown() const { return output_.view; }
    // RecordPasses reads the scene's depth itself and writes frame.depth, so the depth pass is skipped.
    virtual bool ConvertsDepth(const SceneInputs& inputs) const {
        (void)inputs;
        return false;
    }

    Result<void> Resize(VkCommandBuffer commands, VkExtent2D render, VkExtent2D display);
    std::vector<Image*> AllImages();

    VkDescriptorSetLayout depth_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout depth_pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline depth_single_ = VK_NULL_HANDLE;
    VkPipeline depth_multisampled_ = VK_NULL_HANDLE;
    std::unique_ptr<Sharpener> sharpener_;
    VkExtent2D render_{};
    VkExtent2D display_{};
    std::array<Image, 2> depth_;
    std::uint32_t depth_at_ = 0;
    Image output_;
    bool valid_ = false;
};

}  // namespace nightcap::upscale

#endif
