// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_METAL_CHARACTER_TRACKER_H_
#define NIGHTCAP_SRC_METAL_CHARACTER_TRACKER_H_

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include "nightcap/metal/pipeline.h"
#include "nightcap/metal/resources.h"
#include "nightcap/upscale/camera.h"
#include "nightcap/upscale/character_motion.h"

namespace nightcap::metal {

struct StageBindings;

// A character's draw as the scene pass left it. Its bones are read only if the
// upscaler picks it: the client keeps them until the GPU has drawn the frame.
struct CharacterDraw {
    struct Place {
        std::shared_ptr<Buffer> buffer;
        std::uint64_t offset = 0;
    };
    CharacterVertices vertices;
    std::array<Place, 3> streams;
    Place bones;
    Place table;
    Place indices;
    // Names every buffer the draw fetches vertices from. Characters can share
    // the one that holds positions.
    std::uint64_t mesh = 0;
    std::uint32_t index_count = 0;
    std::int32_t base_vertex = 0;
    bool wide = false;
    std::uint8_t cull = 0;
    std::uint8_t winding = 0;
    // Only compared, never followed.
    const Texture* depth = nullptr;
};

std::optional<CharacterDraw> NoteCharacter(const CharacterVertices& vertices, std::uint32_t fetched,
                                           const StageBindings& vertex);

// Picks the characters worth exact motion: those on screen that moved since the
// last upscaled frame. When they cost too much, the player's own comes first, then
// the largest near the player or the camera. The camera's motion is already right
// for the rest.
class CharacterTracker {
public:
    // In render pixels a stud: a character about 10 pixels tall. Smaller ones
    // look no better with their motion.
    static constexpr float kSmallest = 2.0F;
    // A longer step in one frame is a respawn or a teleport.
    static constexpr float kJump = 3.0F;
    // In render pixels a frame. History adds up what is skipped: at 1/16 it
    // smears, and below 1/64 SGSR 2 looks better without.
    static constexpr float kStillPixels = 1.0F / 64.0F;

    struct Chosen {
        const CharacterDraw* draw = nullptr;
        std::uint32_t now = 0;
        std::uint32_t before = 0;
    };

    // `last` is the camera of the frame before, none after a cut. Begins `motion`'s
    // frame and writes the poses there, once each. Looks at up to
    // `poses` and picks up to `triangles`.
    std::span<const Chosen> Follow(std::span<const CharacterDraw> draws, const Texture* depth,
                                   const upscale::Camera& now, const std::optional<upscale::Camera>& last,
                                   VkExtent2D render, upscale::CharacterMotion& motion, std::uint32_t poses,
                                   std::uint32_t triangles);
    // How many poses the last Follow looked at, and whether it left out characters
    // for want of poses or of triangles.
    std::uint32_t posed() const { return static_cast<std::uint32_t>(posed_); }
    bool short_of_poses() const { return short_of_poses_; }
    bool short_of_triangles() const { return short_of_triangles_; }
    // The picked draws, for upscale::CharacterMotion::Record.
    std::span<const upscale::CharacterMesh> Meshes();
    void Advance();
    void Forget();

private:
    using Row = upscale::CharacterMotion::Row;
    struct Tracked {
        std::uint64_t key = 0;
        std::uint32_t at = 0;
        bool drawn = false;
        // Not when a limit left it out: then only its place is known.
        bool posed = true;
        std::array<float, 3> place{};
    };
    struct Candidate {
        const CharacterDraw* draw = nullptr;
        std::array<float, 3> at{};
        float pixels_a_stud = 0.0F;
        // In studs, along the view and beside its middle.
        float ahead = 0.0F;
        float aside = 0.0F;
        float worth = 0.0F;
    };

    enum Skip : std::uint8_t {
        kOtherDepth,
        kOffScreen,
        kSmall,
        kPastPoses,
        kPastTriangles,
        kNew,
        kAmbiguous,
        kDrawnAlready,
        kSamePose,
        kJumped,
        kStill,
        kSkips
    };

    void Rank(const upscale::Camera& now);
    void FindPlayer(const upscale::Camera& now);
    // In studs across, measured once a mesh.
    float Size(const CharacterDraw& draw, std::uint32_t& left);
    // The pose this one was last frame.
    std::expected<Tracked*, Skip> Before(const Tracked& now, const std::array<float, 3>& camera_moved);
    void Report(std::size_t drawn);

    std::vector<Candidate> candidates_;
    std::unordered_map<std::uint64_t, float> sizes_;
    // In world positions, none after a cut or a while in which everyone fit.
    std::optional<std::array<float, 3>> player_;
    std::uint32_t unranked_ = 0;
    std::vector<Tracked> now_, before_;
    upscale::CharacterMotion::Rows rows_;
    std::uint32_t next_row_ = 0;
    std::size_t posed_ = 0;
    bool short_of_poses_ = false;
    bool short_of_triangles_ = false;
    std::vector<Chosen> chosen_;
    std::vector<upscale::CharacterMesh> meshes_;
    std::uint64_t frames_ = 0, seen_ = 0, picked_ = 0, triangles_ = 0;
    std::array<std::uint64_t, kSkips> skipped_{};
    // Frames after a cut, and frames whose bones are relative to the camera.
    std::uint64_t cuts_ = 0, relative_ = 0;
};

}  // namespace nightcap::metal

#endif
