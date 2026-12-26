// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_METAL_PART_TRACKER_H_
#define NIGHTCAP_SRC_METAL_PART_TRACKER_H_

#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

#include "nightcap/metal/pipeline.h"
#include "nightcap/metal/resources.h"
#include "nightcap/upscale/camera.h"
#include "nightcap/upscale/character_motion.h"

namespace nightcap::metal {

struct StageBindings;

struct PartPlace {
    std::array<upscale::CharacterMotion::Row, 3> rows{};
    std::array<float, 3> scale{};
};

struct PartDraw {
    std::shared_ptr<Buffer> positions;
    std::uint64_t positions_offset = 0;
    std::uint32_t stride = 0;
    VkFormat format = VK_FORMAT_UNDEFINED;
    std::shared_ptr<Buffer> indices;
    std::uint64_t indices_offset = 0;
    std::uint32_t index_count = 0;
    std::int32_t base_vertex = 0;
    bool wide = false;
    std::uint8_t cull = 0;
    std::uint8_t winding = 0;
    const Texture* depth = nullptr;
    std::uint32_t slot = 0;
    PartPlace place;
};

// The parts the client moved this frame. It keeps every part's place in a list
// on the GPU, and a kernel writes the ones that moved into new slots of it.
class PartUploads {
public:
    static constexpr std::size_t kMost = 1024;

    void Note(const StageBindings& kernel, std::uint64_t items);
    void Collect(const PartVertices& vertices, const StageBindings& vertex, std::uint32_t first,
                 std::uint32_t instances, const PartDraw& draw, std::vector<PartDraw>& out);
    void Clear();

private:
    struct Upload {
        std::uint32_t slot = 0;
        PartPlace place;
    };

    std::mutex lock_;
    std::vector<Upload> uploads_;
    // For each slot, one more than its place in `uploads_`.
    std::vector<std::uint16_t> at_;
    bool too_many_ = false;
};

// Finds where each moved part was before. Its slot says nothing, as it changes
// with every move: the nearest part with the same mesh and size is the one.
class PartTracker {
public:
    // Of upscale::CharacterMotion's triangles, so a storm of parts leaves the characters most.
    static constexpr std::uint32_t kBudgetShare = 4;
    static constexpr std::uint64_t kRememberedFrames = 32;
    static constexpr std::size_t kMostPairs = 4096;

    std::span<const PartDraw* const> Follow(std::span<const PartDraw> draws, const Texture* depth,
                                            const upscale::Camera& now, const std::optional<upscale::Camera>& last,
                                            VkExtent2D render, std::uint32_t budget);
    // What the last Follow picked, and whether it left out parts for want of triangles.
    std::uint32_t triangles() const { return picked_triangles_; }
    bool short_of() const { return short_of_; }
    void AddMeshes(upscale::CharacterMotion::Rows rows, std::vector<upscale::CharacterMesh>& out) const;
    void Forget() { known_.clear(); }

private:
    struct Known {
        std::uint64_t key = 0;
        std::uint64_t frame = 0;
        PartPlace place;
    };
    struct Seen {
        std::uint64_t key = 0;
        const PartDraw* draw = nullptr;
    };
    struct Pair {
        float distance = 0.0F;
        std::uint32_t seen = 0;
        std::uint32_t known = 0;
    };
    struct Candidate {
        const PartDraw* draw = nullptr;
        PartPlace before;
        float pixels_a_stud = 0.0F;
    };

    void Match(std::span<const Seen> seen, std::span<Known> known);
    void Report(std::size_t moved);

    std::vector<Known> known_, added_;
    std::vector<Seen> seen_;
    std::vector<Pair> pairs_;
    std::vector<Candidate> candidates_;
    std::vector<const PartDraw*> chosen_;
    std::uint32_t picked_triangles_ = 0;
    bool short_of_ = false;
    // Starts past kRememberedFrames, so that frame 0 is always forgotten.
    std::uint64_t frame_ = kRememberedFrames, moved_ = 0, picked_ = 0, triangles_ = 0;
};

}  // namespace nightcap::metal

#endif
