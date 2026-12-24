// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPSCALE_CHARACTER_MOTION_H_
#define NIGHTCAP_UPSCALE_CHARACTER_MOTION_H_

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/graphics/vulkan_device.h"
#include "nightcap/upscale/camera.h"
#include "nightcap/upscale/pass_host.h"
#include "nightcap/upscale/upscaler.h"

namespace nightcap::upscale {

struct CharacterMesh {
    struct Stream {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceSize offset = 0;
        VkDeviceSize stride = 0;
        VkFormat format = VK_FORMAT_UNDEFINED;
    };
    // Position; then the bones and their weights, or the part alone.
    std::array<Stream, 3> streams{};
    bool weighted = false;
    VkBuffer indices = VK_NULL_HANDLE;
    VkDeviceSize index_offset = 0;
    VkIndexType index_type = VK_INDEX_TYPE_UINT16;
    std::uint32_t index_count = 0;
    std::int32_t base_vertex = 0;
    VkCullModeFlags cull = VK_CULL_MODE_NONE;
    VkFrontFace front = VK_FRONT_FACE_CLOCKWISE;
    // Rows from Rows::all, the pose before in the last frame's part; no table is 0.
    std::uint32_t now = 0;
    std::uint32_t before = 0;
    std::uint32_t table = 0;
};

class CharacterMotion final : public PassHost {
public:
    using Row = std::array<float, 4>;

    // A pose is 72 bones of 3 rows, a table one float for each of 256 parts.
    static constexpr std::uint32_t kPoseRows = 216;
    static constexpr std::uint32_t kTableRows = 64;
    static constexpr std::uint32_t kCameraRows = 8;
    static constexpr std::uint32_t kMostDraws = 96;
    static constexpr std::uint32_t kMostTables = 32;
    // Rigid parts have rows of their own after the characters': one table, then
    // each part's place now and before.
    static constexpr std::uint32_t kMostParts = 128;
    static constexpr std::uint32_t kPartRows = 6;
    static constexpr std::uint32_t kPartsAt = kCameraRows + kMostDraws * kPoseRows + kMostTables * kTableRows;
    static constexpr std::uint32_t kRows = kPartsAt + kTableRows + kMostParts * kPartRows;

    // Every frame's rows, and where this frame's kRows start. The first
    // kCameraRows of those are Record's. The frame before's are still there, so a
    // pose is written once and read as both.
    struct Rows {
        Row* all = nullptr;
        std::uint32_t first = 0;
    };

    static Result<std::unique_ptr<CharacterMotion>> Create(const graphics::VulkanDevice& device,
                                                           std::mutex& queue_lock);
    ~CharacterMotion() override;

    Rows Begin();
    // Outside rendering, at most once after each Begin. Fills `inputs.own_motion` from
    // its depth, sizes and jitter.
    Result<void> Record(VkCommandBuffer commands, std::span<const CharacterMesh> meshes, const Matrix& now,
                        const Matrix& before, SceneInputs& inputs);
    VkImage image() const { return motion_.image; }

private:
    struct Pipeline {
        std::array<VkFormat, 3> formats{};
        bool weighted = false;
        bool multisampled = false;
        VkFormat depth = VK_FORMAT_UNDEFINED;
        VkPipeline pipeline = VK_NULL_HANDLE;
        bool operator==(const Pipeline& other) const {
            return formats == other.formats && weighted == other.weighted && multisampled == other.multisampled &&
                   depth == other.depth;
        }
    };

    CharacterMotion(const graphics::VulkanDevice& device, std::mutex& queue_lock) : PassHost(device, queue_lock) {}
    Result<void> Init();
    Result<VkPipeline> PipelineFor(const CharacterMesh& mesh, bool multisampled, VkFormat depth);

    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    std::array<VkShaderModule, 2> vertex_{};
    std::array<VkShaderModule, 2> fragment_{};
    std::vector<Pipeline> pipelines_;
    Slot slot_;
    Image motion_;
    VkExtent2D size_{};
};

}  // namespace nightcap::upscale

#endif
