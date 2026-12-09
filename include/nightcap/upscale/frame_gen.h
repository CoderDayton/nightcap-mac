// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPSCALE_FRAME_GEN_H_
#define NIGHTCAP_UPSCALE_FRAME_GEN_H_

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "nightcap/upscale/camera.h"
#include "nightcap/upscale/pass_host.h"
#include "nightcap/upscale/upscaler.h"

namespace nightcap::upscale {

struct FrameGenInputs {
    // The frame just drawn, display-size, which the generated frame leads up
    // to. It is copied for the next frame, so it needs TRANSFER_SRC usage and
    // GENERAL or TRANSFER_SRC_OPTIMAL layout.
    VkImage color_image = VK_NULL_HANDLE;
    VkImageView color = VK_NULL_HANDLE;
    VkImageLayout color_layout = VK_IMAGE_LAYOUT_GENERAL;
    VkFormat color_format = VK_FORMAT_UNDEFINED;
    // The finished frame, when `color` is the same frame before its UI: the
    // UI is then kept as drawn rather than blended.
    VkImageView presented = VK_NULL_HANDLE;
    VkImageLayout presented_layout = VK_IMAGE_LAYOUT_GENERAL;
    // Written instead of output(): display-size, sampled and storage, in
    // GENERAL. Its alpha holds the inpainting weight at its own precision.
    VkImageView output = VK_NULL_HANDLE;
    // Nothing shows this frame: only what the next one needs is kept, and
    // neither output is written.
    bool discard = false;
    // Render-size depth.comp depth (R32F) and motion vectors in UV units
    // (RG16F), read only when `dilated` is empty.
    VkImageView depth = VK_NULL_HANDLE;
    VkImageView motion = VK_NULL_HANDLE;
    // Or, with none of those, the client's own reverse-Z scene depth: it is
    // resolved here, and the motion is the camera's alone.
    VkImageView scene_depth = VK_NULL_HANDLE;
    VkImageLayout scene_depth_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    std::uint32_t scene_depth_samples = 1;
    std::optional<DilatedScene> dilated;
    VkExtent2D render{};
    VkExtent2D display{};
    Reprojection camera;
    std::function<void(const char* step)> step;
    // FSR 3.1's own scatter for the game's motion instead of the gather, for
    // upscale-bench to compare the two.
    bool scatter_motion = false;
    // Depth and motion from the camera at half the render size: a quarter of
    // their work, a little less detail at depth edges.
    bool half_size_motion = false;
    // Optical flow stops one level short, at 16-pixel blocks: about a quarter of its search.
    bool coarse_flow = false;
};

// AMD FidelityFX frame interpolation 1.1 with its optical flow: from the
// previous frame and this one, the frame halfway between them.
class FrameGen final : public PassHost {
public:
    static Result<std::unique_ptr<FrameGen>> Create(const graphics::VulkanDevice& device, std::mutex& queue_lock);
    // What the device lacks for frame generation, or null.
    static const char* Unsupported(const graphics::VulkanDevice& device);
    ~FrameGen() override;

    // Outside rendering. Writes inputs.output, else output(), display-size RGBA16F in GENERAL.
    Result<void> Record(VkCommandBuffer commands, const FrameGenInputs& inputs);
    VkImageView output() const { return output_.view; }
    VkImage output_image() const { return output_.image; }

private:
    enum Pass {
        kOfPrepareLuma,
        kOfLumaPyramid,
        kOfSceneHistogram,
        kOfSceneDivergence,
        kOfSearch,
        kOfFilter,
        kOfScale,
        kFiSetup,
        kFiReconstructAndDilate,
        kFiReconstructPreviousDepth,
        kFiGameMotion,
        kFiGameMotionPyramid,
        kFiFlowMotion,
        kFiDisocclusion,
        kFiInterpolate,
        kFiInpaintingPyramid,
        kFiInpaint,
        // Ours, for depth and motion from the client's depth and the camera.
        kResolveDepth,
        kResolveDepthMultisampled,
        kMotionFromCamera,
        // Ours, for the game's motion halfway between frames.
        kMotionTiles,
        kGameMotionGather,
        kPasses
    };
    struct Stage {
        VkDescriptorSetLayout set = VK_NULL_HANDLE;
        VkPipelineLayout layout = VK_NULL_HANDLE;
        VkPipeline pipeline = VK_NULL_HANDLE;
    };
    static constexpr std::size_t kFlowLevels = 7;
    // What the images were made for; a change remakes them.
    struct Shape {
        VkExtent2D render{};
        VkExtent2D display{};
        VkFormat color_format = VK_FORMAT_UNDEFINED;
        bool dilates = false;
        bool from_camera = false;
        bool scatter_motion = false;
        bool operator==(const Shape& other) const;
    };

    FrameGen(const graphics::VulkanDevice& device, std::mutex& queue_lock) : PassHost(device, queue_lock) {}
    Result<void> Init();
    std::vector<Image*> Images();
    Result<void> Resize(VkCommandBuffer commands, const Shape& shape);
    // output_ is made only once a frame is written to it, so writing straight
    // into the window never holds it.
    Result<void> MakeOutput(VkCommandBuffer commands);
    void Dispatch(VkCommandBuffer commands, Pass pass, VkDescriptorSet set, std::uint32_t x, std::uint32_t y,
                  std::uint32_t z = 1);

    std::array<Stage, kPasses> stages_{};
    VkBuffer counters_ = VK_NULL_HANDLE;
    VmaAllocation_T* counters_memory_ = nullptr;

    // Optical flow's, named as in the SDK; pairs swap each frame.
    std::array<Image, 2> flow_input_;
    std::array<std::array<Image, kFlowLevels>, 2> flow_;
    Image flow_vector_;
    Image scene_histogram_;
    Image scene_previous_histogram_;
    Image scene_temp_;
    Image scene_change_;
    // Frame interpolation's.
    Image interpolated_depth_;
    Image game_motion_x_;
    Image game_motion_y_;
    Image flow_motion_x_;
    Image flow_motion_y_;
    Image disocclusion_;
    Image inpainting_pyramid_;
    Image previous_color_;
    Image distortion_;
    Image output_;
    // Made only when FSR 3.1 doesn't dilate the scene for us.
    Image dilated_depth_;
    Image dilated_motion_;
    Image previous_depth_;
    // Made only when they come from the client's depth and the camera.
    Image camera_depth_;
    Image camera_motion_;
    // motion_tiles.comp's, a 16th of the render size.
    Image motion_tiles_;

    Shape shape_;
    bool valid_ = false;
    bool odd_ = false;
    std::uint32_t flow_frame_ = 0;
};

}  // namespace nightcap::upscale

#endif
